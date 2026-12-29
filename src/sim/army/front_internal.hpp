#pragma once

#include "pat/sim/army/front.hpp"

namespace pat::sim::army::front {

/// Use the actual unit at the command boundary or its projection through earlier orders.
void check_contingent(const World&, const ArmyRules&, const Army&, Date, Denials&);
void deploy(Army&, const cmd::AssignToFront&);
void bring_home(Army&, const ArmyRules&, Date);

}  // namespace pat::sim::army::front
