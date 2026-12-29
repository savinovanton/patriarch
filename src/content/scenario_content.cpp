#include "pat/content/scenario_content.hpp"

#include "pat/content/load_errors.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/game/score.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "scenario_opening.hpp"
#include "scenario_people.hpp"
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

class ScenarioBuilder {
public:
    ScenarioBuilder(const data::ContentRegistry& registry,
                    const ContentObject& manifest,
                    const FileIndex& index,
                    std::string prefix)
        : registry_(registry), manifest_(manifest), index_(index), prefix_(std::move(prefix)),
          errors_(registry) {}

    ScenarioResult build(detail::ScenarioPreflight preflight) {
        const auto& body = manifest_.object.body;
        out_.key = manifest_.object.id;
        out_.file = manifest_.file;
        out_.name_key = text_of(manifest_, "name_key");
        out_.desc_key = text_of(manifest_, "desc_key");
        const auto* start = value_of<data::DateValue>(body, "start_date");
        out_.start_date = sim::Date::from_ymd(start->year, start->month, start->day);
        if (start->year < detail::kFirstScenarioYear) {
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
        if (preflight != nullptr) {
            check_selection();
            const auto owners = check_provinces();
            detail::read_scenario_people(registry_, manifest_, houses_, branches_, out_, errors_);
            if (errors_.empty()) {
                detail::read_scenario_opening(registry_, domains_, owners, out_, errors_);
            }
            if (out_.people_rules && errors_.empty()) {
                auto built = preflight(out_, 0);
                if (built) {
                    detail::check_opening_links(out_, built.value(), errors_);
                } else {
                    for (const auto& error : built.error()) {
                        errors_.add(error);
                    }
                }
            }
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
            for (const auto path : data::kLegacyDemoDomains) {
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
            const auto* definition = registry_.find("dynasty", dynasty);
            out_.houses.push_back({entry.id,
                                   std::string(dynasty),
                                   object.file,
                                   entry.pos,
                                   entry.body,
                                   object.root,
                                   registry_.root_name(object.root),
                                   definition == nullptr ? core::StringId{} : definition->id,
                                   sim::SuccessionLaw::Majorat,
                                   read_party(object),
                                   {}});
        } else if (entry.kind == data::kScenarioBranchKind) {
            branches_.push_back(&object);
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

    sim::court::Party read_party(const ContentObject& object) {
        const auto* ref = value_of<RefValue>(object.object.body, "party");
        if (ref == nullptr) {
            return sim::court::Party::None;
        }

        // The content loader has already checked the reference.
        const auto* party = registry_.find(data::kCourtPartyKind, ref->id);
        const auto slot = party == nullptr ? 0 : detail::int_of(party->object.body, "slot");
        if (slot < 1 || slot > sim::court::kLastParty) {
            errors_.fail(object,
                         field_pos(object, "party"),
                         ErrorCode::ScenarioReference,
                         std::format("court party '{}' must have a slot in 1..{}, got {}",
                                     ref->id,
                                     sim::court::kLastParty,
                                     slot));
            return sim::court::Party::None;
        }
        return static_cast<sim::court::Party>(slot);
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
        // A custom founder, or a playable house outside the roster, needs one more row per year.
        const bool extra_player =
            out_.custom_house || std::ranges::any_of(out_.playable, [&](const auto& id) {
                return std::ranges::find(out_.scored, id) == out_.scored.end();
            });
        if (out_.scored.size() + (extra_player ? 1u : 0u) > sim::game::kMaxScoredHouses)
            errors_.fail(manifest_,
                         field_pos(manifest_, "scored"),
                         ErrorCode::ScenarioSelection,
                         std::format("score history supports at most {} houses including the player",
                                     sim::game::kMaxScoredHouses));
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

    detail::OpeningOwners check_provinces() {
        detail::OpeningOwners holdings;
        for (const ContentObject* holding : domains_) {
            const auto& object = *holding;
            if (object.object.kind != data::kHoldingKind) {
                continue;
            }
            const auto& body = object.object.body;
            const auto province = ref_id(body, "province");
            const auto owner = ref_id(body, "owner");
            if (!holdings.emplace(province, owner).second) {
                errors_.fail(object,
                             field_pos(object, "province"),
                             ErrorCode::ScenarioOwnership,
                             std::format("more than one holding owns province '{}'", province));
            }
            const auto kind = value_of<data::EnumValue>(body, "owner_kind")->name;
            if (kind == "crown" && owner.empty()) {
                continue;
            }
            if (kind != "dynasty" || !house_dynasties_.contains(owner)) {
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
            const auto held = holdings.find(key);
            if (held == holdings.end() || !held->second.empty()) {
                errors_.fail(manifest_,
                             value.pos,
                             ErrorCode::ScenarioSelection,
                             std::format("foundable province '{}' must be held by the crown", key));
            }
        }
        return holdings;
    }

    const data::ContentRegistry& registry_;
    const ContentObject& manifest_;
    const FileIndex& index_;
    std::string prefix_;
    ErrorSink errors_;
    ScenarioDefinition out_;
    std::vector<const ContentObject*> houses_;
    std::vector<const ContentObject*> branches_;
    std::vector<const ContentObject*> domains_;
    std::set<std::string_view> house_dynasties_;
    std::set<std::string_view> goals_;
};

ScenarioResult
load_scenario(const FileIndex& index, std::string_view id, detail::ScenarioPreflight preflight) {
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
        for (const auto path : data::kLegacyDemoDomains) {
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
    auto result = ScenarioBuilder(loaded.registry, *manifest, index, prefix).build(preflight);
    if (result) {
        result.value().registry = std::make_shared<const data::ContentRegistry>(std::move(loaded.registry));
    }
    return result;
}

}  // namespace

ScenarioResult
detail::read_scenario(const ContentSource& source, std::string_view id, ScenarioPreflight preflight) {
    const ContentSource* roots[]{&source};
    return load_scenario(list_files(roots), id, preflight);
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
        auto loaded = load_scenario(index, id, run_rules ? detail::build_population : nullptr);
        if (!loaded) {
            const auto& found = loaded.error();
            errors.insert(errors.end(), found.begin(), found.end());
        }
    }
    return errors;
}

}  // namespace pat::content
