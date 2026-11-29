#include "pat/content/scenario_content.hpp"

#include "pat/content/load_errors.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/succession_rules.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "typed_accessors.hpp"

namespace pat::content {

namespace {

using data::ContentObject;
using data::ContentSource;
using data::ErrorCode;
using data::LoadError;
using data::RefValue;
using data::SourcePos;
using data::TypedBlock;
using data::TypedList;
using data::Value;
using data::ValueKind;
using detail::field_pos;
using detail::list_of;
using detail::text_of;
using detail::value_of;

constexpr int kFirstScenarioYear = 1600;
constexpr std::array<std::string_view, 4> kLegacyDemoDomains{
    "scenarios/m1/holdings.pd",
    "scenarios/m1/economy_start.pd",
    "scenarios/m1/trade_nodes.pd",
    "scenarios/m1/ai_agents.pd",
};

bool safe_relative_path(std::string_view path) {
    if (path.find_first_of("\\:<>\"|?*") != std::string_view::npos ||
        std::ranges::any_of(path, [](char ch) { return static_cast<unsigned char>(ch) < 32; })) {
        return false;
    }
    for (;;) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.ends_with('.') || part.ends_with(' ')) {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        path.remove_prefix(slash + 1);
    }
}

bool valid_id(std::string_view id) {
    return id.find('/') == std::string_view::npos && safe_relative_path(id);
}

LoadError make_error(const ContentSource& source,
                     std::uint32_t root,
                     std::string file,
                     SourcePos pos,
                     ErrorCode code,
                     std::string message) {
    return {root, source.name(), std::move(file), {pos, code, std::move(message)}};
}

class SelectedSource final : public ContentSource {
public:
    explicit SelectedSource(const ContentSource& source) : source_(&source) {}

    std::vector<std::string> files;

    std::string name() const override { return source_->name(); }
    core::Result<std::vector<std::string>, std::string> list_files() const override {
        return core::Result<std::vector<std::string>, std::string>::ok(files);
    }
    core::Result<std::string, std::string> read_file(std::string_view path) const override {
        return source_->read_file(path);
    }

private:
    const ContentSource* source_;
};

struct FileIndex {
    std::span<const ContentSource* const> roots;
    std::vector<std::vector<std::string>> paths;
    std::vector<LoadError> errors;
};

FileIndex list_files(std::span<const ContentSource* const> roots) {
    FileIndex index{roots, {}, {}};
    for (std::size_t root = 0; root < roots.size(); ++root) {
        auto files = roots[root]->list_files();
        if (files) {
            index.paths.push_back(std::move(files).value());
        } else {
            index.paths.emplace_back();
            index.errors.push_back(make_error(*roots[root],
                                              static_cast<std::uint32_t>(root),
                                              {},
                                              {},
                                              ErrorCode::UnreadableSource,
                                              "cannot read the content root: " + files.error()));
        }
    }
    return index;
}

const Value* raw_field(const std::vector<data::Entry>& entries, std::string_view key) {
    const auto found = std::ranges::find(entries, key, &data::Entry::key);
    return found != entries.end() ? &found->value : nullptr;
}

std::string_view ref_id(const TypedBlock& body, std::string_view field) {
    const auto* value = value_of<RefValue>(body, field);
    return value == nullptr ? std::string_view{} : value->id;
}

// The manifest list selects the files that the normal loader parses and validates. Read the raw
// list here so unreadable and malformed manifests are still diagnosed by that same loader.
struct ManifestSelection {
    std::vector<std::string> includes;
    bool legacy_demo = false;
};

ManifestSelection
select_includes(const ContentSource& source, std::string_view manifest_path, std::string_view id) {
    const auto text = source.read_file(manifest_path);
    if (!text) {
        return {};
    }
    const auto parsed = data::parse_pd(text.value());
    const auto manifest = std::ranges::find_if(parsed.file.entries, [&](const data::Entry& entry) {
        return entry.key == data::kScenarioKind && entry.label == id && entry.value.kind == ValueKind::Block;
    });
    if (manifest == parsed.file.entries.end()) {
        return {};
    }
    const auto* includes = raw_field(manifest->value.entries, "includes");
    ManifestSelection selection;
    const auto* legacy = raw_field(manifest->value.entries, "legacy_demo");
    selection.legacy_demo = id == data::kLegacyDemoScenario && legacy != nullptr &&
                            legacy->kind == ValueKind::Bool && legacy->integer != 0;
    if (includes != nullptr && includes->kind == ValueKind::List) {
        for (const auto& item : includes->items) {
            if (item.kind == ValueKind::String && item.text.ends_with(".pd") &&
                safe_relative_path(item.text)) {
                selection.includes.push_back(item.text);
            }
        }
    }
    return selection;
}

std::optional<sim::Date> person_date(const Value& raw,
                                     sim::Date start,
                                     std::string_view scenario,
                                     std::string_view house,
                                     std::string_view person) {
    if (raw.kind == ValueKind::Date && raw.year >= kFirstScenarioYear &&
        data::is_valid_julian_date(raw.year, raw.month, raw.day)) {
        const auto date = sim::Date::from_ymd(raw.year, raw.month, raw.day);
        return date <= start ? std::optional(date) : std::nullopt;
    }
    if (raw.kind != ValueKind::Int || raw.integer < kFirstScenarioYear || raw.integer > start.year()) {
        return std::nullopt;
    }
    core::HashStream hash;
    for (const auto part : {scenario, house, person}) {
        hash.u64(part.size());
        hash.bytes({reinterpret_cast<const unsigned char*>(part.data()), part.size()});
    }
    const auto day_offset = static_cast<std::int32_t>(static_cast<std::uint32_t>(hash.value()) % 365U);
    const auto date = sim::Date::from_ymd(static_cast<int>(raw.integer), 1, 1) + day_offset;
    return date <= start ? std::optional(date) : std::nullopt;
}

class ScenarioBuilder {
public:
    ScenarioBuilder(const data::ContentRegistry& registry,
                    const ContentObject& manifest,
                    const FileIndex& index,
                    std::string prefix)
        : registry_(registry), manifest_(manifest), index_(index), prefix_(std::move(prefix)),
          errors_(registry) {}

    ScenarioResult build(bool run_rules) {
        const auto& body = manifest_.object.body;
        out_.key = manifest_.object.id;
        out_.file = manifest_.file;
        out_.name_key = text_of(manifest_, "name_key");
        out_.desc_key = text_of(manifest_, "desc_key");
        const auto* start = value_of<data::DateValue>(body, "start_date");
        out_.start_date = sim::Date::from_ymd(start->year, start->month, start->day);
        if (start->year < kFirstScenarioYear) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "start_date"),
                         ErrorCode::ScenarioDate,
                         "scenario starts before 1600-01-01");
        }

        if (const auto* flag = value_of<bool>(body, "legacy_demo"); flag != nullptr && *flag) {
            if (out_.key == data::kLegacyDemoScenario) {
                out_.legacy_demo = true;
            } else {
                errors_.fail(manifest_,
                             field_pos(manifest_, "legacy_demo"),
                             ErrorCode::ScenarioHead,
                             "legacy_demo is reserved for m1_demo");
            }
        }
        out_.crown = ref_id(body, "crown");
        if (const auto* emperor = value_of<data::RulesValue>(body, "emperor")) {
            if (emperor->value.kind == ValueKind::Ref && data::ref_prefix(emperor->value) == "person") {
                out_.emperor = data::ref_name(emperor->value);
            } else {
                errors_.fail(manifest_,
                             emperor->value.pos,
                             ErrorCode::ScenarioReference,
                             "emperor must be a person:house.key reference");
            }
        }
        out_.custom_house = *value_of<bool>(body, "custom_house");
        out_.default_goal = ref_id(body, "default_goal");
        if (const auto* flags = value_of<data::TypedMap>(body, "flags")) {
            for (const auto& flag : flags->entries) {
                out_.flags.emplace_back(flag.name, *flag.value.get_if<std::int64_t>());
            }
        }
        read_references("playable", out_.playable);
        read_references("scored", out_.scored);
        read_references("foundable_provinces", out_.foundable_provinces);
        read_references("start_events", out_.start_events);

        read_includes();
        if (run_rules) {
            check_selection();
            check_provinces();
            check_people();
        }
        if (!errors_.empty()) {
            return ScenarioResult::err(errors_.take());
        }
        return ScenarioResult::ok(std::move(out_));
    }

private:
    void read_references(std::string_view field, std::vector<std::string>& output) {
        if (const auto* values = list_of(manifest_.object.body, field)) {
            std::set<std::string_view> seen;
            for (const auto& value : *values) {
                const auto& key = value.get_if<RefValue>()->id;
                if (!seen.insert(key).second) {
                    errors_.fail(manifest_,
                                 value.pos,
                                 ErrorCode::ScenarioSelection,
                                 std::format("duplicate reference '{}' in {}", key, field));
                }
                output.push_back(key);
            }
        }
    }

    void read_includes() {
        std::set<std::string_view> available;
        for (const auto& paths : index_.paths) {
            available.insert(paths.begin(), paths.end());
        }
        std::set<std::string> seen;
        for (const auto& item : *list_of(manifest_.object.body, "includes")) {
            const auto& path = *item.get_if<std::string>();
            if (!path.ends_with(".pd") || !safe_relative_path(path) || path == data::kScenarioManifest) {
                errors_.fail(manifest_,
                             item.pos,
                             ErrorCode::ScenarioReference,
                             std::format("invalid scenario include '{}'", path));
                continue;
            }
            const auto full_path = prefix_ + path;
            if (!available.contains(full_path)) {
                errors_.fail(manifest_,
                             item.pos,
                             ErrorCode::ScenarioReference,
                             std::format("scenario include '{}' does not exist", path));
                continue;
            }
            if (!seen.insert(full_path).second) {
                errors_.fail(manifest_,
                             item.pos,
                             ErrorCode::ScenarioReference,
                             std::format("duplicate scenario include '{}'", path));
                continue;
            }
            out_.includes.push_back(full_path);
        }
        auto files = out_.includes;
        if (out_.legacy_demo) {
            for (const auto path : kLegacyDemoDomains) {
                if (available.contains(path)) {
                    files.emplace_back(path);
                }
            }
        }

        std::map<std::string_view, std::vector<const ContentObject*>> by_file;
        for (const auto& table : registry_.tables()) {
            for (const auto& object : table.objects()) {
                if (object.file == manifest_.file && &object != &manifest_) {
                    errors_.fail(object,
                                 object.object.pos,
                                 ErrorCode::ScenarioReference,
                                 "scenario.pd must contain only its scenario declaration");
                }
                by_file[object.file].push_back(&object);
            }
        }
        for (const auto& file : files) {
            auto& objects = by_file[file];
            std::ranges::sort(objects, [](const ContentObject* a, const ContentObject* b) {
                return std::tie(a->root, a->object.pos) < std::tie(b->root, b->object.pos);
            });
            for (const ContentObject* object : objects) {
                read_object(*object);
            }
        }
    }

    void read_object(const ContentObject& object) {
        const auto& entry = object.object;
        if (entry.kind == data::kScenarioHouseKind) {
            const auto dynasty = ref_id(entry.body, "dynasty");
            if (!house_dynasties_.insert(dynasty).second) {
                errors_.fail(object,
                             field_pos(object, "dynasty"),
                             ErrorCode::ScenarioReference,
                             std::format("dynasty '{}' is declared by more than one house", dynasty));
            }
            houses_.push_back(&object);
            out_.houses.push_back({entry.id, std::string(dynasty), object.file, entry.pos, entry.body});
        } else if (entry.kind == data::kScenarioGoalPresetKind) {
            goals_.insert(entry.id);
        } else if (entry.kind == data::kScenarioKind) {
            errors_.fail(object,
                         entry.pos,
                         ErrorCode::ScenarioReference,
                         "scenario declarations belong in scenario.pd");
        } else {
            domains_.push_back(&object);
            out_.domain_objects.push_back({object.file, entry});
        }
    }

    void check_selection() {
        if (houses_.empty()) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "includes"),
                         ErrorCode::ScenarioReference,
                         "scenario must include at least one house");
        }
        if (!out_.legacy_demo && !house_dynasties_.contains(out_.crown)) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "crown"),
                         ErrorCode::ScenarioSelection,
                         "crown must name a dynasty with a house in the scenario");
        }
        for (const auto field : {"playable", "scored"}) {
            for (const auto& value : *list_of(manifest_.object.body, field)) {
                const auto& id = value.get_if<RefValue>()->id;
                if (!house_dynasties_.contains(id) ||
                    (field == std::string_view("playable") && id == out_.crown)) {
                    errors_.fail(manifest_,
                                 value.pos,
                                 ErrorCode::ScenarioSelection,
                                 std::format("dynasty '{}' cannot appear in {}", id, field));
                }
            }
        }
        const auto& goals = *list_of(manifest_.object.body, "goal_presets");
        std::vector<std::string> listed;
        read_references("goal_presets", listed);
        for (const auto& value : goals) {
            const auto& key = value.get_if<RefValue>()->id;
            const auto* goal = registry_.find(data::kScenarioGoalPresetKind, key);
            if (goal == nullptr || !goals_.contains(key)) {
                errors_.fail(manifest_,
                             value.pos,
                             ErrorCode::ScenarioSelection,
                             std::format("goal preset '{}' must be defined in an included file", key));
                continue;
            }
            out_.goal_presets.push_back({key,
                                         value_of<data::EnumValue>(goal->object.body, "type")->name,
                                         text_of(*goal, "name_key"),
                                         text_of(*goal, "desc_key")});
        }
        if (std::ranges::find(listed, out_.default_goal) == listed.end()) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "default_goal"),
                         ErrorCode::ScenarioSelection,
                         "default_goal must appear in goal_presets");
        }
        if (out_.legacy_demo && out_.custom_house &&
            (out_.foundable_provinces.size() < 2 || out_.foundable_provinces.size() > 4)) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "foundable_provinces"),
                         ErrorCode::ScenarioSelection,
                         "m1_demo must mark two to four crown holdings for founding a house");
        }
    }

    void check_provinces() {
        std::set<std::string_view> holdings;
        std::set<std::string_view> crown_provinces;
        for (const ContentObject* holding : domains_) {
            const auto& object = *holding;
            if (object.object.kind != data::kHoldingKind) {
                continue;
            }
            const auto& body = object.object.body;
            const auto province = ref_id(body, "province");
            if (!holdings.insert(province).second) {
                errors_.fail(object,
                             field_pos(object, "province"),
                             ErrorCode::ScenarioOwnership,
                             std::format("more than one holding owns province '{}'", province));
            }
            const auto kind = value_of<data::EnumValue>(body, "owner_kind")->name;
            if (kind == "crown" && ref_id(body, "owner").empty()) {
                crown_provinces.insert(province);
            } else if (kind != "dynasty" || !house_dynasties_.contains(ref_id(body, "owner"))) {
                errors_.fail(
                    object,
                    field_pos(object, "owner"),
                    ErrorCode::ScenarioOwnership,
                    std::format("province '{}' must be owned by a scenario dynasty or the crown", province));
            }
        }
        const auto* provinces = registry_.table("province");
        if (provinces != nullptr) {
            for (const auto& province : provinces->objects()) {
                if (!holdings.contains(province.object.id)) {
                    errors_.fail(
                        province,
                        province.object.pos,
                        ErrorCode::ScenarioOwnership,
                        std::format("province '{}' has no holding in '{}'", province.object.id, out_.key));
                }
            }
        }
        for (const auto& value : *list_of(manifest_.object.body, "foundable_provinces")) {
            const auto& key = value.get_if<RefValue>()->id;
            if (!crown_provinces.contains(key)) {
                errors_.fail(manifest_,
                             value.pos,
                             ErrorCode::ScenarioSelection,
                             std::format("foundable province '{}' must be held by the crown", key));
            }
        }
    }

    struct Person {
        const ContentObject* house;
        const data::Entry* entry;
    };

    void check_people() {
        if (out_.legacy_demo) {
            for (const ContentObject* house : houses_) {
                if (detail::has_field(*house, "people")) {
                    errors_.fail(*house,
                                 field_pos(*house, "people"),
                                 ErrorCode::ScenarioHead,
                                 "the legacy demo must have no people");
                }
            }
            return;
        }
        std::map<std::string, Person, std::less<>> people;
        for (const ContentObject* house : houses_) {
            read_people(*house, people);
        }
        const auto emperor = people.find(out_.emperor);
        if (emperor == people.end() || ref_id(emperor->second.house->object.body, "dynasty") != out_.crown) {
            errors_.fail(manifest_,
                         field_pos(manifest_, "emperor"),
                         ErrorCode::ScenarioReference,
                         "emperor must refer to a person in the crown's house");
        }
        for (const auto& item : people) {
            const auto& person = item.second;
            const auto& entry = *person.entry;
            for (const auto field : {"father", "mother", "spouse"}) {
                const auto* target = raw_field(entry.value.entries, field);
                if (target == nullptr) {
                    continue;
                }
                const auto target_key = target->text.find('.') != std::string::npos
                                            ? target->text
                                            : person.house->object.id + "." + target->text;
                if (target->kind != ValueKind::Ident || !people.contains(target_key)) {
                    errors_.fail(*person.house,
                                 target->pos,
                                 ErrorCode::ScenarioReference,
                                 std::format("unknown person '{}' in {}", target->text, field));
                }
            }
            for (const auto& field : entry.value.entries) {
                check_person_references(*person.house, field.value);
            }
        }
    }

    void read_people(const ContentObject& house, std::map<std::string, Person, std::less<>>& people) {
        const auto* block = value_of<data::RulesValue>(house.object.body, "people");
        if (block == nullptr || block->value.kind != ValueKind::Block || block->value.entries.empty()) {
            errors_.fail(house,
                         field_pos(house, "people"),
                         ErrorCode::ScenarioHead,
                         "house must have at least one living member and exactly one adult head");
            return;
        }
        int heads = 0;
        for (const auto& entry : block->value.entries) {
            if (entry.key != "p" || !entry.label || entry.label->empty() ||
                entry.label->find('.') != std::string::npos || entry.op != data::Op::Eq ||
                entry.value.kind != ValueKind::Block) {
                errors_.fail(house, entry.pos, ErrorCode::ScenarioReference, "expected p \"key\" { ... }");
                continue;
            }
            const auto key = house.object.id + "." + *entry.label;
            if (!people.try_emplace(key, Person{&house, &entry}).second) {
                errors_.fail(house,
                             entry.pos,
                             ErrorCode::ScenarioReference,
                             std::format("duplicate person '{}'", key));
                continue;
            }
            const auto* head = raw_field(entry.value.entries, "head");
            if (head != nullptr && head->kind != ValueKind::Bool) {
                errors_.fail(house, head->pos, ErrorCode::ScenarioHead, "head must be yes or no");
            }
            const bool is_head = head != nullptr && head->kind == ValueKind::Bool && head->integer != 0;
            if (is_head) {
                ++heads;
            }
            if (const auto* alive = raw_field(entry.value.entries, "alive");
                alive != nullptr && (alive->kind != ValueKind::Bool || alive->integer == 0)) {
                errors_.fail(house,
                             alive->pos,
                             ErrorCode::ScenarioHead,
                             "scenario people must be alive at the start date");
            }
            const auto born = checked_date(house, entry, "born");
            const auto married = raw_field(entry.value.entries, "married");
            if (married != nullptr) {
                const auto marriage = checked_date(house, entry, "married");
                if (born && marriage && sim::age_years(*born, *marriage) < 15) {
                    errors_.fail(house,
                                 married->pos,
                                 ErrorCode::ScenarioDate,
                                 "married must be at least 15 years after born");
                }
            }
            if (is_head && born &&
                sim::age_years(*born, out_.start_date) < sim::SuccessionRules::defaults().adult_age) {
                errors_.fail(
                    house, head->pos, ErrorCode::ScenarioHead, "head must be adult at the start date");
            }
        }
        if (heads != 1) {
            errors_.fail(
                house, block->value.pos, ErrorCode::ScenarioHead, "house must have exactly one head = yes");
        }
    }

    std::optional<sim::Date>
    checked_date(const ContentObject& house, const data::Entry& person, std::string_view field) {
        const auto* raw = raw_field(person.value.entries, field);
        const auto date = raw == nullptr
                              ? std::nullopt
                              : person_date(*raw, out_.start_date, out_.key, house.object.id, *person.label);
        if (!date) {
            errors_.fail(house,
                         raw == nullptr ? person.pos : raw->pos,
                         ErrorCode::ScenarioDate,
                         std::format("{} must be a Julian date or year in [1600-01-01, start_date]", field));
        }
        return date;
    }

    void check_person_references(const ContentObject& house, const Value& value) {
        if (value.kind == ValueKind::Ref) {
            const auto prefix = data::ref_prefix(value);
            const auto kind = prefix == "party" ? data::kCourtPartyKind : prefix;
            if ((kind == "trait" || kind == data::kOfficeKind || kind == data::kCourtPartyKind ||
                 kind == "event" || kind == "province" || kind == "dynasty") &&
                registry_.find(kind, data::ref_name(value)) == nullptr) {
                errors_.fail(house,
                             value.pos,
                             ErrorCode::ScenarioReference,
                             std::format("unknown scenario reference '{}'", value.text));
            }
        }
        for (const auto& item : value.items) {
            check_person_references(house, item);
        }
        for (const auto& entry : value.entries) {
            check_person_references(house, entry.value);
        }
    }

    const data::ContentRegistry& registry_;
    const ContentObject& manifest_;
    const FileIndex& index_;
    std::string prefix_;
    ErrorSink errors_;
    ScenarioDefinition out_;
    std::vector<const ContentObject*> houses_;
    std::vector<const ContentObject*> domains_;
    std::set<std::string_view> house_dynasties_;
    std::set<std::string_view> goals_;
};

ScenarioResult load_scenario(const FileIndex& index, std::string_view id, bool run_rules) {
    if (!index.errors.empty()) {
        return ScenarioResult::err(index.errors);
    }
    if (!valid_id(id)) {
        return ScenarioResult::err({make_error(*index.roots.front(),
                                               0,
                                               std::string(data::kScenarioDirectory),
                                               {1, 1},
                                               ErrorCode::ScenarioReference,
                                               "invalid scenario id")});
    }
    const auto prefix = std::format("{}{}/", data::kScenarioDirectory, id);
    const auto manifest_path = prefix + std::string(data::kScenarioManifest);
    std::optional<std::size_t> manifest_root;
    for (std::size_t root = 0; root < index.roots.size(); ++root) {
        if (std::ranges::find(index.paths[root], manifest_path) != index.paths[root].end()) {
            manifest_root = root;
        }
    }
    if (!manifest_root) {
        return ScenarioResult::err({make_error(*index.roots.front(),
                                               0,
                                               manifest_path,
                                               {1, 1},
                                               ErrorCode::ScenarioReference,
                                               "scenario manifest does not exist")});
    }
    const auto selection = select_includes(*index.roots[*manifest_root], manifest_path, id);
    std::set<std::string, std::less<>> active_files{manifest_path};
    for (const auto& path : selection.includes) {
        active_files.insert(prefix + path);
    }
    if (selection.legacy_demo) {
        for (const auto path : kLegacyDemoDomains) {
            active_files.emplace(path);
        }
    }

    std::vector<SelectedSource> selected;
    for (std::size_t root = 0; root < index.roots.size(); ++root) {
        auto& source = selected.emplace_back(*index.roots[root]);
        for (const auto& path : index.paths[root]) {
            if (!path.starts_with(data::kScenarioDirectory) || active_files.contains(path)) {
                source.files.push_back(path);
            }
        }
    }
    std::vector<const ContentSource*> roots;
    for (const auto& source : selected) {
        roots.push_back(&source);
    }

    data::LoadOptions options;
    options.include_scenario_files = true;
    auto loaded = data::load_content(roots, data::content_schemas(), options);
    if (!loaded.ok()) {
        return ScenarioResult::err(std::move(loaded.errors));
    }
    const auto* manifest = loaded.registry.find(data::kScenarioKind, id);
    if (manifest == nullptr || manifest->file != manifest_path || manifest->root != *manifest_root) {
        return ScenarioResult::err({make_error(*index.roots[*manifest_root],
                                               static_cast<std::uint32_t>(*manifest_root),
                                               manifest_path,
                                               {1, 1},
                                               ErrorCode::ScenarioReference,
                                               std::format("manifest must declare scenario \"{}\"", id))});
    }
    return ScenarioBuilder(loaded.registry, *manifest, index, prefix).build(run_rules);
}

}  // namespace

ScenarioResult load_scenario(const ContentSource& source, std::string_view id) {
    const ContentSource* roots[]{&source};
    return load_scenario(list_files(roots), id, true);
}

ScenarioResult load_scenario(const std::filesystem::path& root, std::string_view id) {
    return load_scenario(data::DirectorySource(root), id);
}

std::vector<LoadError> lint_scenarios(std::span<const ContentSource* const> roots, bool run_rules) {
    const auto index = list_files(roots);
    if (!index.errors.empty()) {
        return index.errors;
    }
    std::set<std::string> ids;
    std::vector<LoadError> errors;
    for (std::size_t root = 0; root < index.paths.size(); ++root) {
        for (const auto& path : index.paths[root]) {
            if (const auto id = data::scenario_id_from_manifest(path); !id.empty()) {
                if (valid_id(id)) {
                    ids.emplace(id);
                } else {
                    errors.push_back(make_error(*roots[root],
                                                static_cast<std::uint32_t>(root),
                                                path,
                                                {1, 1},
                                                ErrorCode::ScenarioReference,
                                                "invalid scenario id"));
                }
            }
        }
    }
    for (const auto& id : ids) {
        auto loaded = load_scenario(index, id, run_rules);
        if (!loaded) {
            const auto& found = loaded.error();
            errors.insert(errors.end(), found.begin(), found.end());
        }
    }
    return errors;
}

}  // namespace pat::content
