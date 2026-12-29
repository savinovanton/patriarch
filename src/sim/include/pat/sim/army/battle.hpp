#pragma once

#include "pat/sim/army/battle_terms.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <array>
#include <cstdint>

namespace pat::sim::army {

struct BattleContext {
    Terrain terrain = Terrain::Plain;
    std::array<int, 2> martial{};
    std::array<int, 2> fort_level{};
    std::array<int, 2> wall_pm{1000, 1000};
    /// Actual power contributed by a relieving rebel garrison, after its sally share.
    std::int64_t sally_power = 0;
};

/// Shared battle power chain against no enemy counters, terrain or fortifications.
/// Supply is supplied explicitly so front service uses the same authoritative arithmetic.
[[nodiscard]] std::int64_t neutral_battle_power(const ArmyRules&, const Army&, int martial, int supply_x100);

/// Pure estimate: no random draw, world access or changes to either army.
[[nodiscard]] BattleReport estimate_battle(const ArmyRules&,
                                           const Army& attacker,
                                           const Army& defender,
                                           const BattleContext&,
                                           economy::Breakdown* attacker_power = nullptr,
                                           economy::Breakdown* defender_power = nullptr,
                                           economy::Breakdown* probability = nullptr);

/// `roll` is the single army.battle draw; retreats[i] is the route for side i if it loses.
/// The caller supplies report metadata and applies losses, experience and commander effects.
[[nodiscard]] BattleReport resolve_battle(const ArmyRules&,
                                          const Army& attacker,
                                          const Army& defender,
                                          const BattleContext&,
                                          std::uint64_t roll,
                                          const std::array<ProvinceId, 2>& retreats);

/// Historical report explanations use only saved values, including the saved probability.
/// Branch CVs were not saved: the historical power tree shows aggregate P0 instead.
void battle_power_breakdown(const BattleSide&, economy::Breakdown&);
void battle_probability_breakdown(const BattleReport&, economy::Breakdown&);
void battle_losses_breakdown(const BattleSide&, economy::Breakdown&);

struct BattleFactor {
    std::uint16_t code = 0;
    std::int64_t contribution = 0;
    bool operator==(const BattleFactor&) const = default;
};

/// Marginal changes to the winning power advantage: replace one winner factor with
/// the loser's saved factor, keeping every other factor fixed. Values overlap rather
/// than forming an additive decomposition. Sorted by absolute contribution, then code.
/// The final candidate compares the saved additive garrison bonuses.
[[nodiscard]] std::array<BattleFactor, kBattleMultCount + 2> battle_deciding_factors(const BattleReport&);

}  // namespace pat::sim::army
