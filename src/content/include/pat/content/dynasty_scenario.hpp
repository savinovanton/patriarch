#pragma once

#include "pat/core/rng.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>

namespace pat::sim {
struct BirthContent;
struct DemographyRules;
struct MarriageRules;
class Simulation;
}  // namespace pat::sim

namespace pat::content {

inline constexpr std::string_view kDynastyScenarioKey = "dynasty.v1";
// FNV-1a of the scenario key; distinct from the legacy CLI dynasty-mode session.
inline constexpr std::uint64_t kDynastyScenarioId = 0x6F49BB05F40FDFAAULL;
inline constexpr std::string_view kSuccessionScenarioKey = "succession.v1";
inline constexpr std::uint64_t kSuccessionScenarioId = core::fnv1a64(kSuccessionScenarioKey);
inline constexpr std::string_view kSuccessionV2ScenarioKey = "succession.v2";
inline constexpr std::uint64_t kSuccessionV2ScenarioId = core::fnv1a64(kSuccessionV2ScenarioKey);
inline constexpr std::string_view kSuccessionV3ScenarioKey = "succession.v3";
inline constexpr std::uint64_t kSuccessionV3ScenarioId = core::fnv1a64(kSuccessionV3ScenarioKey);
inline constexpr std::int32_t kSuccessionDays = 730;

inline constexpr std::string_view kCampaignKey = "m1";

[[nodiscard]] constexpr bool is_succession_scenario(std::string_view key) noexcept {
    return key == kSuccessionScenarioKey || key == kSuccessionV2ScenarioKey ||
           key == kSuccessionV3ScenarioKey;
}

[[nodiscard]] constexpr bool has_manual_marriages(std::string_view key) noexcept {
    return key == kCampaignKey || (is_succession_scenario(key) && key != kSuccessionScenarioKey);
}

struct SuccessionHouse {
    sim::DynastyId dynasty;
    std::string_view key;
    std::string_view holding_key;
};

// These IDs are part of the existing succession.v1 world and save layout.
inline constexpr std::array kSuccessionHouses{
    SuccessionHouse{sim::DynastyId(0), "sheremetev", "ru_moskva"},
    SuccessionHouse{sim::DynastyId(1), "golitsyn", "ru_tver"},
    SuccessionHouse{sim::DynastyId(2), "dolgorukov", "ru_kolomna"},
    SuccessionHouse{sim::DynastyId(3), "apraksin", "ru_mozhaisk"},
};

[[nodiscard]] const SuccessionHouse* succession_house(std::string_view key);
[[nodiscard]] const SuccessionHouse* succession_house(sim::DynastyId dynasty);

/// A fixed, versioned family fixture: four houses, twelve living members per house and archived
/// founder couples. Only setup randomness depends on seed; no files or live content are consulted.
[[nodiscard]] sim::World make_dynasty_scenario(std::uint64_t seed);

/// Starts the selected fixture house with appointment succession and a planned death.
[[nodiscard]] sim::World make_succession_scenario(std::uint64_t seed,
                                                  sim::DynastyId player = kSuccessionHouses.front().dynasty);

/// The same negotiation rules are used for dynasty.v1 and new short games.
[[nodiscard]] std::shared_ptr<const sim::MarriageRules> dynasty_marriage_rules();

/// Legacy v2 sessions retain the pre-calibration proposal policy.
[[nodiscard]] std::shared_ptr<const sim::MarriageRules> succession_v2_marriage_rules();

/// Setup, simulation and presentation must agree on the rules for the loaded scenario.
[[nodiscard]] std::shared_ptr<const sim::MarriageRules>
succession_marriage_rules(std::string_view scenario_key);

/// Starts the same succession story with a marriageable roster and a pending envoy for the player.
[[nodiscard]] sim::World
make_succession_v2_scenario(std::uint64_t seed, sim::DynastyId player = kSuccessionHouses.front().dynasty);

/// Starts the v2 family fixture with house treasuries and a rivalry between the head and his brother.
[[nodiscard]] sim::World
make_succession_v3_scenario(std::uint64_t seed, sim::DynastyId player = kSuccessionHouses.front().dynasty);

/// Installs health, conception and education with the session's population rules. Only historical
/// sessions add the temporary matchmaker. Newer sessions install E8 separately.
void install_dynasty_scenario_systems(sim::Simulation& simulation,
                                      const sim::DemographyRules& demography,
                                      bool legacy_matchmaking,
                                      const sim::BirthContent* campaign_births = nullptr);

}  // namespace pat::content
