#pragma once

#include "pat/sim/army/tables.hpp"

#include <span>
#include <vector>

namespace pat::sim {
struct Command;
class World;
}  // namespace pat::sim

namespace pat::sim::army {
class Routes;

namespace attrition {
/// Snapshot for systems following movement, battle and supply. Keeps army id order.
/// A disbanded army has PosKind::None and cannot be charged on the same boundary.
[[nodiscard]] std::vector<Army>
project_units(const World&, const ArmyRules&, const Routes*, std::span<const Command>);
}  // namespace attrition

}  // namespace pat::sim::army
