#pragma once

#include "pat/sim/army/tables.hpp"

#include <cstddef>

namespace pat::sim::army::battle {

/// Project a recorded side once. None marks dispersal, OnEdge a retreat whose ETA is fixed on apply.
/// Used while pairing units, allocating the day's supply and finally committing ResolveBattle.
[[nodiscard]] Army aftermath(const ArmyRules&, Army, const BattleReport&, std::size_t side);

}  // namespace pat::sim::army::battle
