#pragma once
#include "pat/content/load_errors.hpp"
#include "pat/sim/religion/tables.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace pat::sim {
class World;
}

namespace pat::content {

struct ScenarioPeopleSetup;

// Names stay symbolic until they can be resolved against the scenario World.
struct ReligionHouse {
    std::string dynasty;
    sim::religion::DynastyFaithRow row;
};
struct ReligionProvince {
    std::string province;
    sim::religion::ProvinceFaithRow row;
};
struct ReligionSetup {
    std::uint8_t default_faith = 0;
    sim::religion::ChurchState church;
    std::vector<ReligionHouse> dynasties;
    std::vector<ReligionProvince> provinces;
};

struct ReligionContent {
    sim::religion::ReligionRules rules;
    std::uint64_t rules_hash = 0;
    std::optional<ReligionSetup> setup = std::nullopt;
};
using ReligionRulesResult = core::Result<sim::religion::ReligionRules, std::vector<data::LoadError>>;
using ReligionSetupResult = core::Result<std::optional<ReligionSetup>, std::vector<data::LoadError>>;
using ReligionContentResult = core::Result<ReligionContent, std::vector<data::LoadError>>;
// Requires an error-free registry (data/balance/religion.pd and data/religion/faiths.pd). Trait hints
// reference existing E7 traits but never mutate them; faith references are resolved by the registry.
[[nodiscard]] ReligionRulesResult build_religion_rules(const data::ContentRegistry& registry);
[[nodiscard]] ReligionSetupResult build_religion_setup(const data::ContentRegistry& registry,
                                                       const sim::religion::ReligionRules& rules);
/// Opt-in initialization for session assembly. Without setup, all provinces inherit the official faith.
/// The registry must be the one whose string IDs are stored in the world.
[[nodiscard]] core::Result<void>
seed_m1_religion(sim::World& world, const data::ContentRegistry& registry, const ReligionContent& content);
/// Resolves symbolic keys using the dynasty and province IDs assigned during scenario assembly.
[[nodiscard]] core::Result<void> seed_m1_religion(ScenarioPeopleSetup& setup, const ReligionContent& content);
[[nodiscard]] ReligionContentResult build_religion_content(const data::ContentRegistry& registry);
[[nodiscard]] ReligionContentResult load_religion_content(std::span<const data::ContentSource* const> roots);
[[nodiscard]] ReligionContentResult load_religion_content(const data::ContentSource& root);
}  // namespace pat::content
