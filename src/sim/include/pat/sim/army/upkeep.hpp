#pragma once

#include "pat/sim/army/command_types.hpp"
#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/economy/settlement.hpp"

#include <memory>

namespace pat::sim {
class Simulation;
}  // namespace pat::sim

namespace pat::sim::army {
/// Monthly payroll adjustment, after any supply losses. Negative closing treasury means unpaid.
/// The returned receipt is deterministic and never draws a random number.
[[nodiscard]] cmd::AttritionEntry pay_step(const ArmyRules&, const Army&, bool unpaid) noexcept;

/// Monthly expense 105 for the account's paid regiments and fortresses. Use the same
/// source for settlement and forecasts, including a shared treasury.
[[nodiscard]] std::shared_ptr<const economy::ExpenseSource>
make_army_expense_source(std::shared_ptr<const ArmyRules> rules);

/// Register after the economy settlement and court salary systems, before crisis settlement.
void install_army_ledger_systems(Simulation&);
}  // namespace pat::sim::army
