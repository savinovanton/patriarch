#pragma once

#include "pat/sim/army/rules.hpp"
#include "pat/sim/world.hpp"

#include <string>
#include <vector>

// The army invariants that need the balance (docs/dev/army-model.md section 13), next to the structural
// ones World::check_invariants() checks without them (E16-T02): A-6 the limits of the world, of a house, of
// the crown and of the rebels; A-1 the largest army; A-7 the length of a levy. The smallest army is not an
// invariant here: an army below the minimum is disbanded by the tick that made it so (A-1).

namespace pat::sim::army {
class Routes;

/// Empty when every rule-dependent army invariant holds; otherwise human-readable violations.
[[nodiscard]] std::vector<std::string>
check_army_invariants(const World& world, const ArmyRules& rules, const Routes* routes = nullptr);

}  // namespace pat::sim::army
