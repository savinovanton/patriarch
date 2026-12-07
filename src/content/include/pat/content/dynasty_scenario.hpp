#pragma once

#include "pat/sim/world.hpp"

#include <cstdint>
#include <string_view>

namespace pat::sim {
class Simulation;
}

namespace pat::content {

inline constexpr std::string_view kDynastyScenarioKey = "dynasty.v1";
// FNV-1a of the scenario key; distinct from the legacy CLI dynasty-mode session.
inline constexpr std::uint64_t kDynastyScenarioId = 0x6F49BB05F40FDFAAULL;

/// A fixed, versioned family fixture: four houses, twelve living members per house and archived
/// founder couples. Only setup randomness depends on seed; no files or live content are consulted.
[[nodiscard]] sim::World make_dynasty_scenario(std::uint64_t seed);

/// Adds the fixture's health, birth, education and temporary matchmaking systems after the common
/// dynasty systems. SessionContent::dynasty_v1() is the normal installation path.
void install_dynasty_scenario_systems(sim::Simulation& simulation);

}  // namespace pat::content
