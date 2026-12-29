#pragma once

#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/front_math.hpp"

namespace pat::sim::army {

/// Orders, UI prompts and AI contingent selection share these checks.
[[nodiscard]] Denials
check_front_assignment(const World&, const ArmyRules&, DynastyId, const cmd::AssignToFront&);
[[nodiscard]] Denials
check_front_recall(const World&, const ArmyRules&, DynastyId, const cmd::RecallFromFront&);

/// Install after the monthly wage receipts. A campaign without the northern front is unchanged.
void install_army_front_system(Simulation&);

}  // namespace pat::sim::army
