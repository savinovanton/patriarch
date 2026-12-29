#pragma once

#include "pat/sim/army/tables.hpp"

namespace pat::sim {
class World;
namespace economy {
class Breakdown;
}
}  // namespace pat::sim

namespace pat::sim::army {

struct RevoltPopulation {
    std::uint32_t peasants = 0, townsfolk = 0, cossacks = 0;
};

struct RevoltForces {
    Composition comp{};
    std::uint8_t quality = 0;
};

/// Eligible population only; an absent economy or unknown province yields zero.
[[nodiscard]] RevoltPopulation revolt_population(const World&, ProvinceId);

/// Size is independent of the random composition. Reject a small muster without advancing the stream.
[[nodiscard]] std::uint32_t
revolt_size(const ArmyRules&, RevoltPopulation, std::int32_t unrest, economy::Breakdown* = nullptr) noexcept;

/// Same troop mix for a given eligible strength, including an explicit historical uprising.
[[nodiscard]] RevoltForces
revolt_forces_at_size(const ArmyRules&, RevoltPopulation, std::uint32_t count, std::uint64_t roll) noexcept;

/// Pure §9.9 muster with validated rules and one supplied roll. The caller checks
/// minimum size, cooldowns and world limits, and removes the returned people.
/// Below the unrest threshold (or with no eligible people), returns empty forces.
[[nodiscard]] RevoltForces
revolt_forces(const ArmyRules&, RevoltPopulation, std::int32_t unrest, std::uint64_t roll) noexcept;

}  // namespace pat::sim::army
