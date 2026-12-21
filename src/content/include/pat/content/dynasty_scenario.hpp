#pragma once

#include "pat/core/rng.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string_view>

namespace pat::sim {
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

[[nodiscard]] constexpr bool has_manual_marriages(std::string_view key) noexcept {
    return key == kSuccessionV2ScenarioKey || key == kSuccessionV3ScenarioKey;
}

[[nodiscard]] constexpr bool is_succession_scenario(std::string_view key) noexcept {
    return key == kSuccessionScenarioKey || has_manual_marriages(key);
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

/// The short scenario uses the same immutable marriage rules for setup, commands and the UI.
[[nodiscard]] std::shared_ptr<const sim::MarriageRules> succession_v2_marriage_rules();

/// Starts the same succession story with a marriageable roster and a pending envoy for the player.
[[nodiscard]] sim::World
make_succession_v2_scenario(std::uint64_t seed, sim::DynastyId player = kSuccessionHouses.front().dynasty);

/// Starts the v2 family fixture with house treasuries and a rivalry between the head and his brother.
[[nodiscard]] sim::World
make_succession_v3_scenario(std::uint64_t seed, sim::DynastyId player = kSuccessionHouses.front().dynasty);

/// Adds the fixture's health, birth, education and temporary matchmaking systems after the common
/// dynasty systems. SessionContent::dynasty_v1() is the normal installation path.
void install_dynasty_scenario_systems(sim::Simulation& simulation, bool legacy_matchmaking = true);

}  // namespace pat::content
