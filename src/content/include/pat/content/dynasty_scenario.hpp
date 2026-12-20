#pragma once

#include "pat/core/rng.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace pat::sim {
class Simulation;
}

namespace pat::content {

inline constexpr std::string_view kDynastyScenarioKey = "dynasty.v1";
// FNV-1a of the scenario key; distinct from the legacy CLI dynasty-mode session.
inline constexpr std::uint64_t kDynastyScenarioId = 0x6F49BB05F40FDFAAULL;
inline constexpr std::string_view kSuccessionScenarioKey = "succession.v1";
inline constexpr std::uint64_t kSuccessionScenarioId = core::fnv1a64(kSuccessionScenarioKey);
inline constexpr std::int32_t kSuccessionDays = 730;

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

/// Adds the fixture's health, birth, education and temporary matchmaking systems after the common
/// dynasty systems. SessionContent::dynasty_v1() is the normal installation path.
void install_dynasty_scenario_systems(sim::Simulation& simulation);

}  // namespace pat::content
