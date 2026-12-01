#pragma once

#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/world.hpp"

#include <string>
#include <vector>

// The crisis invariants that need the rules (docs/dev/throne-crisis-model.md section 12), next to the
// structural ones World::check_invariants() checks without them. E12-T02 covers C-3 (after the first
// recalculation the stability equals base + the sum of the contributions clamped to 0...100, exactly),
// the parts of C-6 and C-9 bounded by the balance (members per plot, claims per house) and the agenda
// levels within the levels of each project. C-4 and C-5 are properties of the recalculation sequence
// (E12-T05, T06); C-12 of the money (E12-T12, T15).

namespace pat::sim {

/// Empty when every rule-dependent crisis invariant holds; otherwise human-readable violations.
[[nodiscard]] std::vector<std::string> check_crisis_invariants(const World& world,
                                                               const crisis::CrisisRules& rules);

}  // namespace pat::sim
