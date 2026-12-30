#pragma once

#include "pat/sim/army/battle.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace pat::sim {
struct Command;
struct TickContext;
class World;
}  // namespace pat::sim

namespace pat::sim::army::battle {

/// nullopt means that this officer will not be alive at the command boundary.
[[nodiscard]] std::optional<int> projected_martial(const World&, CharacterId, std::span<const Command>);

/// Ordered command consequences shared by a field encounter and a siege assault.
void commander_effects(const World&, TickContext&, const ArmyRules&, const BattleReport&);

/// Commit one participant's own casualties and command consequences.
[[nodiscard]] Army aftermath(const ArmyRules&, Army, const BattleSide&, bool won, ProvinceId retreat);

/// The resulting rows of field battle participants, sorted by army id.
[[nodiscard]] std::vector<Army> changes(const World&, const ArmyRules&, std::span<const Command>);

/// Project a recorded side once. None marks dispersal, OnEdge a retreat whose ETA is fixed on apply.
/// Used while pairing units, allocating the day's supply and finally committing ResolveBattle.
[[nodiscard]] Army aftermath(const ArmyRules&, Army, const BattleReport&, std::size_t side);

}  // namespace pat::sim::army::battle
