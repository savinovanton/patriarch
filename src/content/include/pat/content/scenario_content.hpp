#pragma once

#include "pat/core/result.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/data/content_source.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/demography.hpp"
#include "pat/sim/marriage_rules.hpp"
#include "pat/sim/names.hpp"
#include "pat/sim/succession_rules.hpp"
#include "pat/sim/traits.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::content {

struct ScenarioPersonLink {
    std::string key;  // Fully qualified house.person key.
    data::SourcePos pos;
};

struct ScenarioPerson {
    std::string key;
    data::SourcePos pos;
    sim::Date born = sim::kNoDate;
    sim::Sex sex = sim::Sex::Male;
    std::string name;  // Empty means automatic.
    std::string father_name;
    std::optional<ScenarioPersonLink> father;
    std::optional<ScenarioPersonLink> mother;
    std::optional<ScenarioPersonLink> spouse;
    std::optional<sim::Date> married;
    data::SourcePos marriage_pos;
    data::SourcePos heir_pos;
    sim::Legitimacy status = sim::Legitimacy::Legitimate;
    std::optional<std::array<core::Fixed32, sim::kSkillCount>> skills;
    std::optional<std::array<std::uint16_t, sim::kTraitSlots>> traits;
    std::optional<core::Fixed32> piety;
    sim::Education education;
    bool head = false;
    bool heir = false;
    bool historical = false;
};

struct ScenarioHouseCard {
    std::string blurb_key;
    std::optional<std::string> badge_key = std::nullopt;
    std::optional<std::string> region_key = std::nullopt;
};

struct ScenarioHouse {
    std::string key;
    std::string dynasty;
    std::string file;
    data::SourcePos pos;
    data::TypedBlock fields;  // Positioned input for T06 domain builders.
    std::uint32_t root = 0;
    std::string source;
    core::StringId dynasty_name;
    sim::SuccessionLaw succession_law = sim::SuccessionLaw::Majorat;
    sim::court::Party party = sim::court::Party::None;
    std::vector<ScenarioPerson> people;
    std::optional<ScenarioHouseCard> card = std::nullopt;
    std::optional<std::size_t> branch_offset = std::nullopt;  // First appended branch member.
};

struct ScenarioPeopleRules {
    sim::NamePools names;
    std::vector<core::StringId> name_ids;  // Indexed like names.given_names.
    sim::TraitCatalog traits;
    sim::DemographyRules demography = sim::kDefaultDemography;
    sim::MarriageRules marriage = sim::MarriageRules::defaults();
    std::vector<std::string> faith_by_house;  // Indexed in manifest house order.
    sim::SuccessionRules succession = sim::SuccessionRules::defaults();
};

struct ScenarioGoalPreset {
    std::string key;
    std::string type;
    std::string name_key;
    std::string desc_key;
};

struct ScenarioDomainObject {
    std::string file;
    data::TypedObject object;
};

struct ScenarioOpening;
struct AiAgentDefinition;
struct ArmyContent;

struct ScenarioDefinition {
    std::string key;
    std::string file;
    std::string name_key;
    std::string desc_key;
    sim::Date start_date;
    std::string crown;
    std::string emperor;
    bool custom_house = false;
    // Only the pre-E30, character-free m1_demo adapter may use this profile. T07/T08 replace it.
    bool legacy_demo = false;
    std::vector<std::string> playable;
    std::vector<std::string> scored;
    std::vector<std::string> foundable_provinces;
    std::string default_goal;
    std::vector<ScenarioGoalPreset> goal_presets;
    std::vector<std::string> includes;                 // Root-relative, in manifest order.
    std::vector<ScenarioHouse> houses;                 // Include order, then file order.
    std::vector<ScenarioDomainObject> domain_objects;  // Included domain objects, in manifest order.
    std::vector<std::pair<std::string, std::int64_t>> flags;
    std::vector<std::string> start_events;
    std::optional<ScenarioPeopleRules> people_rules;
    std::shared_ptr<const ScenarioOpening> opening = {};  // Resolved definitions, independent of the seed.
    // The scenario and its runtime systems must resolve names, traits and province keys in one ID space.
    std::shared_ptr<const data::ContentRegistry> registry = {};
};

// Profiles also cover playable houses. Bind them only after the player has chosen a house.
[[nodiscard]] std::span<const AiAgentDefinition>
scenario_agents(const ScenarioDefinition& definition) noexcept;
[[nodiscard]] const ArmyContent* scenario_army(const ScenarioDefinition& definition) noexcept;
[[nodiscard]] bool scenario_war(const ScenarioDefinition& definition) noexcept;

using ScenarioResult = core::Result<ScenarioDefinition, std::vector<data::LoadError>>;

/// Loads the manifest and included files. Checks the roster in a local World and returns typed data.
[[nodiscard]] ScenarioResult load_scenario(const data::ContentSource& source, std::string_view id);
[[nodiscard]] ScenarioResult load_scenario(const std::filesystem::path& root, std::string_view id);

using ScenarioBuildLog = std::vector<sim::Command>;

struct ScenarioPeopleSetup {
    sim::World world;
    std::map<std::string, sim::DynastyId, std::less<>> dynasties;  // By referenced dynasty definition.
    std::map<std::string, sim::CharacterId, std::less<>> people;   // By fully qualified person key.
    ScenarioBuildLog log;
    std::map<std::string, sim::ProvinceId, std::less<>> provinces = {};
};

using ScenarioPeopleResult = core::Result<ScenarioPeopleSetup, std::vector<data::LoadError>>;

/// Builds the houses and their living people in a new dynasty-mode world. Requires a loaded
/// non-legacy definition. A rejection discards the local world and its setup journal.
[[nodiscard]] ScenarioPeopleResult build_people(const ScenarioDefinition& definition, std::uint64_t seed);

/// Builds the seed-specific world before a player is selected. Includes starting wealth, offices
/// and parties. No changes survive an invalid order. The legacy M1 observer uses load_m1_scenario.
[[nodiscard]] ScenarioPeopleResult build_scenario_world(const ScenarioDefinition& definition,
                                                        std::uint64_t seed);

/// Applies scenario loading to every manifest in the ordered roots for contentlint.
[[nodiscard]] std::vector<data::LoadError> lint_scenarios(std::span<const data::ContentSource* const> roots,
                                                          bool run_rules);

}  // namespace pat::content
