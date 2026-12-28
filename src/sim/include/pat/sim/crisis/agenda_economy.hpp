#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/settlement.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace pat::sim {
class World;
struct CourtRules;

namespace crisis {

/// Crown war and purge upkeep, charged by the monthly settlement.
[[nodiscard]] std::shared_ptr<const economy::ExpenseSource>
make_agenda_expense_source(std::shared_ptr<const CrisisRules> rules);

/// One additive term in the effective tax level of crown provinces. The caller combines all terms
/// before clamping to the economy's tax policy range.
[[nodiscard]] std::int32_t agenda_crown_tax_shift(const World& world) noexcept;

/// Append the January 1 quotas for the freshly chosen levels. Commands are applied on January 2,
/// with the period starting on January 1 and running until the following January 1.
void append_annual_agenda_quotas(const World& world,
                                 const CrisisRules& rules,
                                 const CourtRules& court_rules,
                                 std::int8_t tax_level,
                                 std::int8_t war_level,
                                 std::vector<Command>& out);

}  // namespace crisis
}  // namespace pat::sim
