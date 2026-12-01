#include "pat/content/history_content.hpp"

#include "pat/data/content_schemas.hpp"
#include "pat/data/history_schemas.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <tuple>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using detail::enum_index_of;
using detail::field_pos;
using detail::has_field;
using detail::text_of;

using data::ContentObject;
using data::ContentTable;
using data::DateValue;
using data::ErrorCode;
using data::LoadError;
using data::SourcePos;

bool key_ok(std::string_view key, std::size_t max) {
    return !key.empty() && key.size() <= max && std::ranges::all_of(key, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    });
}

auto date_tuple(const DateValue& d) {
    return std::tie(d.year, d.month, d.day);
}

/// Rank of a level in the hierarchy: a parent must have a smaller rank than its child.
int level_rank(HistUnitLevel level) {
    switch (level) {
        case HistUnitLevel::Razryad:
        case HistUnitLevel::Land:
            return 0;
        case HistUnitLevel::Sotnya:
            return 2;
        default:
            return 1;
    }
}

class Builder {
public:
    explicit Builder(const data::ContentRegistry& registry) : registry_(registry) {}

    HistoryAtlasResult build() {
        for_each(data::kHistSourceKind, [this](const ContentObject& o) { add_source(o); });
        for_each(data::kHistPolityKind, [this](const ContentObject& o) { add_polity(o); });
        for_each(data::kHistUnitKind, [this](const ContentObject& o) { add_unit(o); });
        for_each(data::kHistBorderKind, [this](const ContentObject& o) { add_border(o); });
        check_polities();
        check_units();
        if (!errors_.empty()) {
            std::stable_sort(errors_.begin(), errors_.end(), [](const LoadError& a, const LoadError& b) {
                return std::tie(a.root, a.file, a.diagnostic.pos, a.diagnostic.code, a.diagnostic.message) <
                       std::tie(b.root, b.file, b.diagnostic.pos, b.diagnostic.code, b.diagnostic.message);
            });
            return HistoryAtlasResult::err(std::move(errors_));
        }
        const auto by_id = [](const auto& a, const auto& b) { return a.id < b.id; };
        std::ranges::sort(atlas_.sources, by_id);
        std::ranges::sort(atlas_.polities, by_id);
        std::ranges::sort(atlas_.units, by_id);
        std::ranges::sort(atlas_.borders, by_id);
        atlas_.content_hash = registry_.content_hash();
        return HistoryAtlasResult::ok(std::move(atlas_));
    }

private:
    const data::ContentRegistry& registry_;
    HistoryAtlas atlas_;
    std::vector<LoadError> errors_;
    std::map<std::string, const ContentObject*, std::less<>> polity_objects_;
    std::map<std::string, const ContentObject*, std::less<>> unit_objects_;

    template <class Fn>
    void for_each(std::string_view kind, Fn&& fn) {
        if (const ContentTable* table = registry_.table(kind)) {
            for (const ContentObject& object : table->objects()) {
                fn(object);
            }
        }
    }

    void fail(const ContentObject& object, SourcePos pos, std::string message) {
        errors_.push_back(LoadError{object.root,
                                    registry_.root_name(object.root),
                                    object.file,
                                    data::Diagnostic{pos, ErrorCode::ContentRule, std::move(message)}});
    }

    static std::vector<std::string> strings_of(const ContentObject& object, std::string_view name) {
        std::vector<std::string> out;
        if (const auto* list = detail::list_of(object.object.body, name)) {
            for (const data::TypedValue& v : *list) {
                if (const auto* s = v.get_if<std::string>()) {
                    out.push_back(*s);
                } else if (const auto* r = v.get_if<data::RefValue>()) {
                    out.push_back(r->id);
                }
            }
        }
        return out;
    }

    static std::string ref_of(const ContentObject& object, std::string_view name) {
        const auto* r = detail::value_of<data::RefValue>(object.object.body, name);
        return r != nullptr ? r->id : std::string{};
    }

    HistFact read_fact(const ContentObject& object) {
        HistFact f;
        if (const auto* period = detail::block_of(object.object.body, "period")) {
            if (const auto* from = detail::value_of<DateValue>(*period, "from")) {
                f.period.from = *from;
            }
            if (const auto* to = detail::value_of<DateValue>(*period, "to")) {
                f.period.to = *to;
                if (date_tuple(*to) < date_tuple(f.period.from)) {
                    fail(object,
                         field_pos(object, "period"),
                         std::format(
                             "{} '{}': period ends before it starts", object.object.kind, object.object.id));
                }
            }
        }
        f.sources = strings_of(object, "sources");
        f.confidence = static_cast<HistConfidence>(enum_index_of(object, "confidence"));
        if (const auto* b = detail::value_of<bool>(object.object.body, "disputed")) {
            f.disputed = *b;
        }
        f.note = text_of(object, "note");
        if (f.sources.empty()) {
            fail(object,
                 field_pos(object, "sources"),
                 std::format("{} '{}' needs a source", object.object.kind, object.object.id));
        } else if (f.confidence == HistConfidence::Documented) {
            const bool other = std::ranges::any_of(f.sources, [this](const std::string& id) {
                const ContentObject* s = registry_.find(data::kHistSourceKind, id);
                return s != nullptr &&
                       enum_index_of(*s, "kind") != static_cast<std::size_t>(HistSourceKind::Own);
            });
            if (!other) {
                fail(object,
                     field_pos(object, "confidence"),
                     std::format("{} '{}' is documented but cites only own reconstructions",
                                 object.object.kind,
                                 object.object.id));
            }
        }
        return f;
    }

    void add_source(const ContentObject& object) {
        HistSource s;
        s.id = object.object.id;
        s.kind = static_cast<HistSourceKind>(enum_index_of(object, "kind"));
        s.title = text_of(object, "title");
        s.edition = text_of(object, "edition");
        s.url = text_of(object, "url");
        s.manifest = text_of(object, "manifest");
        s.note = text_of(object, "note");
        if (s.title.empty()) {
            fail(object, field_pos(object, "title"), "title must not be empty");
        }
        atlas_.sources.push_back(std::move(s));
    }

    void add_polity(const ContentObject& object) {
        HistPolity p;
        p.id = object.object.id;
        p.name_key = text_of(object, "name_key");
        p.role = static_cast<HistPolityRole>(enum_index_of(object, "role"));
        p.overlord = ref_of(object, "overlord");
        p.zone = text_of(object, "zone");
        p.fact = read_fact(object);
        if (has_field(object, "zone") && !key_ok(p.zone, 24)) {
            fail(object,
                 field_pos(object, "zone"),
                 std::format("zone '{}' must match [a-z0-9-]{{1,24}}", p.zone));
        }
        if (p.role == HistPolityRole::Autonomous && p.overlord.empty()) {
            fail(object, object.object.pos, std::format("autonomous polity '{}' needs an overlord", p.id));
        }
        polity_objects_[p.id] = &object;
        atlas_.polities.push_back(std::move(p));
    }

    void add_unit(const ContentObject& object) {
        HistUnit u;
        u.id = object.object.id;
        u.name_key = text_of(object, "name_key");
        u.level = static_cast<HistUnitLevel>(enum_index_of(object, "level"));
        u.polity = ref_of(object, "polity");
        u.parent = ref_of(object, "parent");
        u.seat = text_of(object, "seat");
        u.provinces = strings_of(object, "provinces");
        u.fact = read_fact(object);
        std::set<std::string_view> seen;
        for (const std::string& key : u.provinces) {
            if (!key_ok(key, 32)) {
                fail(object,
                     field_pos(object, "provinces"),
                     std::format("province key '{}' must match [a-z0-9-]{{1,32}}", key));
            } else if (!seen.insert(key).second) {
                fail(object,
                     field_pos(object, "provinces"),
                     std::format("province '{}' is listed twice", key));
            }
        }
        if (has_field(object, "seat")) {
            if (!key_ok(u.seat, 32)) {
                fail(object,
                     field_pos(object, "seat"),
                     std::format("seat '{}' must match [a-z0-9-]{{1,32}}", u.seat));
            } else if (!u.provinces.empty() && !seen.contains(u.seat)) {
                fail(object,
                     field_pos(object, "seat"),
                     std::format("seat '{}' is not one of the provinces", u.seat));
            }
        }
        unit_objects_[u.id] = &object;
        atlas_.units.push_back(std::move(u));
    }

    void add_border(const ContentObject& object) {
        HistBorder b;
        b.id = object.object.id;
        const std::vector<std::string> between = strings_of(object, "between");
        b.by = ref_of(object, "by");
        b.fact = read_fact(object);
        if (between.size() != 2 || between[0] == between[1]) {
            fail(object,
                 field_pos(object, "between"),
                 std::format("border '{}' needs two different polities", b.id));
        } else {
            b.between = {between[0], between[1]};
        }
        atlas_.borders.push_back(std::move(b));
    }

    void check_polities() {
        std::map<std::string_view, std::string_view> overlord;
        for (const HistPolity& p : atlas_.polities) {
            overlord[p.id] = p.overlord;
        }
        for (const HistPolity& p : atlas_.polities) {
            std::string_view at = p.overlord;
            for (std::size_t steps = 0; !at.empty(); ++steps) {
                if (at == p.id || steps > overlord.size()) {
                    const ContentObject& o = *polity_objects_.at(p.id);
                    fail(o,
                         field_pos(o, "overlord"),
                         std::format("polity '{}' is its own overlord (cycle)", p.id));
                    break;
                }
                const auto it = overlord.find(at);
                at = it != overlord.end() ? it->second : std::string_view{};
            }
        }
    }

    void check_units() {
        std::map<std::string_view, const HistUnit*> by_id;
        for (const HistUnit& u : atlas_.units) {
            by_id[u.id] = &u;
        }
        std::map<std::pair<HistUnitLevel, std::string_view>, std::string_view> owner;
        for (const HistUnit& u : atlas_.units) {
            const ContentObject& o = *unit_objects_.at(u.id);
            if (!u.parent.empty()) {
                const auto it = by_id.find(u.parent);
                if (it != by_id.end()) {
                    const HistUnit& parent = *it->second;
                    if (parent.polity != u.polity) {
                        fail(o,
                             field_pos(o, "parent"),
                             std::format("unit '{}' and its parent '{}' belong to different polities",
                                         u.id,
                                         parent.id));
                    }
                    if (level_rank(parent.level) >= level_rank(u.level)) {
                        fail(o,
                             field_pos(o, "parent"),
                             std::format(
                                 "parent '{}' of unit '{}' is not of a higher level", parent.id, u.id));
                    }
                }
            }
            for (const std::string& key : u.provinces) {
                const auto [it, fresh] = owner.emplace(std::pair{u.level, std::string_view(key)}, u.id);
                if (!fresh) {
                    fail(o,
                         field_pos(o, "provinces"),
                         std::format(
                             "province '{}' is in both '{}' and '{}' of one level", key, it->second, u.id));
                }
            }
        }
    }
};

}  // namespace

bool HistPeriod::contains(const data::DateValue& date) const {
    return date_tuple(from) <= date_tuple(date) && (!to || date_tuple(date) <= date_tuple(*to));
}

const HistPolity* HistoryAtlas::polity(std::string_view id) const {
    const auto it = std::ranges::lower_bound(polities, id, {}, &HistPolity::id);
    return it != polities.end() && it->id == id ? &*it : nullptr;
}

const HistUnit* HistoryAtlas::unit(std::string_view id) const {
    const auto it = std::ranges::lower_bound(units, id, {}, &HistUnit::id);
    return it != units.end() && it->id == id ? &*it : nullptr;
}

std::vector<std::string> HistoryAtlas::disputed() const {
    std::vector<std::string> out;
    for (const HistPolity& p : polities) {
        if (p.fact.disputed) {
            out.push_back(p.id);
        }
    }
    for (const HistUnit& u : units) {
        if (u.fact.disputed) {
            out.push_back(u.id);
        }
    }
    for (const HistBorder& b : borders) {
        if (b.fact.disputed) {
            out.push_back(b.id);
        }
    }
    std::ranges::sort(out);
    return out;
}

HistoryAtlasResult build_history(const data::ContentRegistry& registry) {
    return Builder(registry).build();
}

HistoryAtlasResult load_history_content(std::span<const data::ContentSource* const> roots) {
    const data::SchemaSet schemas = data::content_schemas();
    data::LoadResult loaded = data::load_content(roots, schemas);
    if (!loaded.ok()) {
        return HistoryAtlasResult::err(std::move(loaded.errors));
    }
    return build_history(loaded.registry);
}

HistoryAtlasResult load_history_content(const data::ContentSource& root) {
    const data::ContentSource* roots[] = {&root};
    return load_history_content(roots);
}

std::vector<std::string> missing_province_keys(const HistoryAtlas& atlas,
                                               std::span<const std::string> map_keys) {
    const std::set<std::string_view> known(map_keys.begin(), map_keys.end());
    std::set<std::string> missing;
    for (const HistUnit& u : atlas.units) {
        for (const std::string& key : u.provinces) {
            if (!known.contains(key)) {
                missing.insert(key);
            }
        }
        if (!u.seat.empty() && !known.contains(u.seat)) {
            missing.insert(u.seat);
        }
    }
    return {missing.begin(), missing.end()};
}

}  // namespace pat::content
