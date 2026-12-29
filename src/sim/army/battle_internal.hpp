#pragma once

#include "pat/sim/army/tables.hpp"

#include <cstddef>
#include <span>
#include <vector>

namespace pat::sim {
struct Command;
class World;
}  // namespace pat::sim

namespace pat::sim::army::battle {

/// Army command bonuses always use the skills of a living commander.
[[nodiscard]] int commander_martial(const World&, CharacterId);

/// The resulting rows of all battle participants, sorted by army id.
[[nodiscard]] std::vector<Army> changes(const World&, const ArmyRules&, std::span<const Command>);

/// Project a recorded side once. None marks dispersal, OnEdge a retreat whose ETA is fixed on apply.
/// Used while pairing units, allocating the day's supply and finally committing ResolveBattle.
[[nodiscard]] Army aftermath(const ArmyRules&, Army, const BattleReport&, std::size_t side);

}  // namespace pat::sim::army::battle
