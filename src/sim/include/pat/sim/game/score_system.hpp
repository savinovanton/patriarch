#pragma once

#include "pat/sim/game/score.hpp"
#include "pat/sim/system.hpp"

#include <memory>
#include <vector>

namespace pat::sim::game {

/// Writes the missing snapshots of this 1 January (1703...1780) for a running game. Existing
/// snapshots are immutable. False outside that window or when the complete batch cannot fit.
/// The new-game flow can call this on its start date before the first calendar advance.
[[nodiscard]] bool record_annual_scores(World& world,
                                        const GameRules& rules,
                                        std::span<const DynastyId> scored,
                                        const SuccessionRules& succession = SuccessionRules::defaults());

/// Records annual score snapshots for the scenario houses and the current player.
[[nodiscard]] std::unique_ptr<System> make_score_system(
    GameRules rules, std::vector<DynastyId> scored, SuccessionRules succession = SuccessionRules::defaults());

}  // namespace pat::sim::game
