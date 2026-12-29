#include "pat/content/m1_scenario.hpp"

#include "pat/content/demography_content.hpp"
#include "pat/content/economy_content.hpp"
#include "pat/content/game_score_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/m1_content.hpp"
#include "pat/content/m1_economy_content.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/content/relations_content.hpp"
#include "pat/content/traits_content.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/data/ai_schemas.hpp"
#include "pat/data/army_schemas.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/court_schemas.hpp"
#include "pat/data/credits_schemas.hpp"
#include "pat/data/crisis_schemas.hpp"
#include "pat/data/demography_schemas.hpp"
#include "pat/data/diplomacy_schemas.hpp"
#include "pat/data/event_schemas.hpp"
#include "pat/data/game_score_schemas.hpp"
#include "pat/data/graph_schemas.hpp"
#include "pat/data/history_schemas.hpp"
#include "pat/data/influence_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/relations_schemas.hpp"
#include "pat/data/religion_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/mapdata/map_validate.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <string_view>
#include <utility>
#include <vector>

#include "opening_economy.hpp"

namespace pat::content {

namespace {

using ScenarioResult = core::Result<M1Scenario>;
using WorldResult = core::Result<M1World>;
using DefinitionsResult = core::Result<M1Definitions>;

// The explicit loaders and contentlint validate the staged setups. Ordinary M1 definitions
// remain independent of their references until E16-T20 and E31-T17 install those systems.
// Manifest-scoped E30 files are also excluded by the default data::load_content options.
class M1Source final : public data::ContentSource {
public:
    explicit M1Source(const data::ContentSource& source) : source_(source) {}

    std::string name() const override { return source_.name(); }

    core::Result<std::vector<std::string>, std::string> list_files() const override {
        auto files = source_.list_files();
        if (files) {
            std::erase(files.value(), "scenarios/m1/military.pd");
            std::erase(files.value(), "scenarios/m1/faiths.pd");
        }
        return files;
    }

    core::Result<std::string, std::string> read_file(std::string_view path) const override {
        return source_.read_file(path);
    }

private:
    const data::ContentSource& source_;
};

WorldResult fail(std::string message) {
    return WorldResult::err({1, std::move(message)});
}

std::uint64_t replay_id(std::uint64_t content_hash) {
    core::HashStream hash;
    hash.u64(0x31762e316dULL);  // m1.v1
    hash.u64(content_hash);
    return hash.value();
}

}  // namespace

mapdata::GenParams m1_map_params() {
    return {.width = 512, .height = 256, .seed = 7, .province_count = kM1ProvinceCount, .threads = 1};
}

DefinitionsResult load_m1_definitions(const data::ContentSource& source,
                                      const mapdata::MapData& map,
                                      std::span<const std::string> map_keys) {
    const auto fail_definition = [](std::string message) {
        return DefinitionsResult::err({1, std::move(message)});
    };
    const M1Source active_source(source);
    auto loaded = data::load_content(active_source, data::content_schemas());
    if (!loaded.ok()) {
        return fail_definition(format_errors(loaded.errors));
    }
    const auto errors = validate_m1_definitions(loaded.registry);
    if (!errors.empty()) {
        return fail_definition(format_errors(errors));
    }
    for (const std::string_view kind : {"dynasty", "skill", "trait"}) {
        if (const auto* table = loaded.registry.table(kind); table == nullptr || table->empty()) {
            return fail_definition(std::format("M1 requires at least one '{}' definition", kind));
        }
    }
    auto traits = build_trait_catalog(loaded.registry);
    if (!traits) {
        return fail_definition(format_errors(traits.error()));
    }
    if (const auto* table = loaded.registry.table(data::kRelationsRulesKind); table && !table->empty()) {
        const auto relations = build_relations_rules(loaded.registry);
        if (!relations)
            return fail_definition(format_errors(relations.error()));
    }
    sim::game::GameRules game_rules;
    if (const auto* table = loaded.registry.table(data::kGameRulesKind); table && !table->empty()) {
        auto rules = build_game_score_rules(loaded.registry);
        if (!rules)
            return fail_definition(format_errors(rules.error()));
        game_rules = std::move(rules).value();
    }
    auto bindings = bind_scenario_provinces(loaded.registry, map, map_keys);
    if (!bindings) {
        return fail_definition(format_errors(bindings.error()));
    }
    auto economy_rules = build_economy_rules(loaded.registry);
    if (!economy_rules) {
        return fail_definition(format_errors(economy_rules.error()));
    }
    if (economy_rules.value().crown_account_mode != sim::economy::CrownAccountMode::Separate) {
        return fail_definition(
            "M1 needs a separate crown account until the scenario defines an emperor dynasty");
    }
    auto economy = build_m1_economy_content(loaded.registry, economy_rules.value());
    if (!economy) {
        return fail_definition(format_errors(economy.error()));
    }
    sim::DemographyRules demography = sim::kDefaultDemography;
    if (const auto* table = loaded.registry.table(data::kDemographyRulesKind); table && !table->empty()) {
        auto rules = build_demography_rules(loaded.registry);
        if (!rules) {
            return fail_definition(format_errors(rules.error()));
        }
        demography = std::move(rules).value();
    }
    auto localized = loc::load_localization(source);
    if (!localized.ok()) {
        std::string messages;
        for (const auto& error : localized.errors) {
            messages += error.format() + '\n';
        }
        return fail_definition(std::move(messages));
    }
    constexpr std::array<std::string_view, 6> localized_kinds{
        "province", "dynasty", "skill", "trait", data::kHonorRankKind, data::kTradeNodeKind};
    for (const std::string_view kind : localized_kinds) {
        const auto* table = loaded.registry.table(kind);
        if (table == nullptr) {
            continue;
        }
        for (const auto& object : table->objects()) {
            for (const std::string_view field : {"name_key", "desc_key"}) {
                if (const auto* value = object.object.body.find(field)) {
                    const auto& key = *value->get_if<std::string>();
                    if (!localized.localizer.contains("ru", key)) {
                        return fail_definition(std::format("{}:{}:{}: missing Russian localisation key '{}'",
                                                           object.file,
                                                           value->pos.line,
                                                           value->pos.column,
                                                           key));
                    }
                    if (kind == data::kHonorRankKind || kind == data::kTradeNodeKind) {
                        std::string name;
                        if (!localized.localizer.format_to(name, key).ok() || name.empty()) {
                            return fail_definition(
                                std::format("{} name '{}' must be a nonempty text without arguments",
                                            kind == data::kHonorRankKind ? "honor rank" : "trade node",
                                            key));
                        }
                    }
                }
            }
        }
    }

    auto province_names = detail::opening_province_names(
        loaded.registry, bindings.value(), localized.localizer, map.province_list.size());
    if (!province_names)
        return fail_definition(province_names.error().message);
    auto honor_ranks = build_honor_ranks(loaded.registry);
    return DefinitionsResult::ok(
        {std::move(loaded.registry),
         std::move(bindings).value(),
         std::move(province_names).value(),
         std::move(localized.localizer),
         demography,
         std::move(honor_ranks),
         std::make_shared<const sim::TraitCatalog>(std::move(traits).value()),
         std::make_shared<const sim::economy::EconomyRules>(std::move(economy_rules).value()),
         std::make_shared<const M1EconomyContent>(std::move(economy).value()),
         {},
         game_rules});
}

core::Result<M1World> build_m1_world(const M1Definitions& definitions,
                                     const mapdata::MapData& map,
                                     std::uint64_t seed,
                                     std::span<const std::string> map_keys) {
    if (!definitions.economy_rules || !definitions.economy) {
        return fail("M1 world requires complete economy definitions");
    }
    // A keyed (PMD2) map was validated by mapdata::load_map; a generated or PMD1 map is checked here.
    if (map_keys.empty()) {
        if (const auto valid = mapdata::validate_map(map); !valid) {
            return fail(std::format("invalid M1 map: {}", valid.error().message));
        }
    }
    sim::World world(sim::Date::from_ymd(1703, 1, 1), seed);
    if (!world.enable_dynasty_mode() || !world.enable_economy()) {
        return fail("cannot initialize M1 world modes");
    }
    // Presentation-only ranks, the court kinds and the crisis kinds stay out of the compatibility hash
    // until their systems are installed in the scenario (E10-T20, court-model.md section 13.2; E12-T22).
    std::vector<std::string_view> excluded_kinds;
    excluded_kinds.push_back(data::kHonorRankKind);
    excluded_kinds.push_back(data::kInfluenceRulesKind);
    // The legacy M1 observer has no GameSetup. Its saves predate scored sessions.
    excluded_kinds.push_back(data::kGameRulesKind);
    for (const std::string_view kind : data::kCourtKinds) {
        excluded_kinds.push_back(kind);
    }
    for (const std::string_view kind : data::kCrisisKinds) {
        excluded_kinds.push_back(kind);
    }
    // Army rules and setup are opt-in until E16-T20.
    for (const std::string_view kind : data::kArmyKinds) {
        excluded_kinds.push_back(kind);
    }
    // The province graph has its own hash, ProvinceGraph::hash(), until E16-T20 (army-model.md section 5).
    for (const std::string_view kind : data::kGraphKinds) {
        excluded_kinds.push_back(kind);
    }
    // Events have their own hash, pat::sim::events::EventSet::hash() (ADR-0008 D8).
    for (const std::string_view kind : data::kEventKinds) {
        excluded_kinds.push_back(kind);
    }
    // AI is installed only in E17-T19, with a separate AiRules::hash().
    for (const std::string_view kind : data::kAiKinds) {
        excluded_kinds.push_back(kind);
    }
    excluded_kinds.insert(excluded_kinds.end(), data::kDiplomacyKinds.begin(), data::kDiplomacyKinds.end());
    // Religion has its own ReligionRules::hash() (key 27) until E31-T17 installs its systems.
    excluded_kinds.insert(excluded_kinds.end(), data::kReligionKinds.begin(), data::kReligionKinds.end());
    // Relations balance already participates in compatibility (E7-T27, house-relations-model.md section 16).
    // Historical metadata (Geo-7) is presentation and map data, never simulation rules.
    excluded_kinds.insert(excluded_kinds.end(), data::kHistoryKinds.begin(), data::kHistoryKinds.end());
    // Credits are a screen of the menu (UI-213): every new data source of the map would otherwise
    // change the compatibility hash (Geo-7; E5-A7 had to repin simcli_m1 for one attribution).
    excluded_kinds.push_back(data::kCreditKind);
    excluded_kinds.push_back(data::kScenarioRevenueKind);
    excluded_kinds.push_back(data::kScenarioBranchKind);
    excluded_kinds.push_back(data::kScenarioWarKind);
    const std::uint64_t content_hash = definitions.registry.content_hash_excluding(excluded_kinds);
    world.set_economy_rules_hash(content_hash);

    detail::OpeningDynasties dynasties;
    for (const auto& definition : definitions.registry.table("dynasty")->objects()) {
        dynasties.emplace(definition.object.id, world.create_dynasty(definition.id));
    }
    const auto seeds = detail::opening_provinces(definitions.registry);
    if (!seeds) {
        return WorldResult::err(seeds.error());
    }
    const auto province_ids = detail::install_opening_economy(
        world, dynasties, seeds.value(), *definitions.economy_rules, *definitions.economy);
    if (!province_ids) {
        return WorldResult::err(province_ids.error());
    }

    auto map_to_world = detail::opening_map_to_world(
        definitions.registry, definitions.bindings, province_ids.value(), map.province_list.size());
    if (!map_to_world) {
        return WorldResult::err(map_to_world.error());
    }

    return WorldResult::ok(
        {std::move(world), replay_id(content_hash), content_hash, std::move(map_to_world).value()});
}

core::Result<M1Scenario> load_m1_scenario(const std::filesystem::path& root,
                                          const mapdata::MapData& map,
                                          std::uint64_t seed,
                                          std::span<const std::string> map_keys) {
    const data::DirectorySource source(root);
    auto loaded = load_m1_definitions(source, map, map_keys);
    if (!loaded)
        return ScenarioResult::err(loaded.error());
    auto& definitions = loaded.value();
    auto built = build_m1_world(definitions, map, seed, map_keys);
    if (!built)
        return ScenarioResult::err(built.error());
    auto& initial = built.value();
    return ScenarioResult::ok({std::move(initial.world),
                               initial.replay_id,
                               initial.content_hash,
                               std::move(initial.map_to_world),
                               std::move(definitions.province_names),
                               std::move(definitions.registry),
                               definitions.demography,
                               std::move(definitions.honor_ranks),
                               std::move(definitions.traits),
                               std::move(definitions.economy_rules),
                               definitions.game_rules});
}

}  // namespace pat::content
