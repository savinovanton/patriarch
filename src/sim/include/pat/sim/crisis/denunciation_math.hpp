#pragma once

#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <cstdint>

namespace pat::sim {
class World;
}  // namespace pat::sim

namespace pat::sim::crisis {

struct DenunciationChance {
    PlotId plot = 0;
    bool truth = false;
    std::int32_t credibility = 0;  ///< Signed per-mille points.
    std::uint16_t p_confirm = 0;
    std::uint16_t false_expose = 0;
};

/// Computes the current odds without changing the world. The optional breakdown uses per-mille units.
[[nodiscard]] DenunciationChance denunciation_chance(const World& world,
                                                     const CrisisRules& rules,
                                                     const Denunciation& denunciation,
                                                     economy::Breakdown* details = nullptr);

/// Maps a supplied per-mille roll to 1 (confirmed), 2 (false and exposed), or 3 (inconclusive).
[[nodiscard]] std::uint8_t denunciation_verdict(const DenunciationChance& chance,
                                                std::uint16_t roll) noexcept;

}  // namespace pat::sim::crisis
