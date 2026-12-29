#pragma once

#include "pat/sim/army/projection.hpp"

namespace pat::sim::army {
namespace upkeep {
/// Paid units only. Returned order is province, then army id, as required by tag 190.
[[nodiscard]] std::vector<Army>
payroll_rows(const World&, const ArmyRules&, const Routes*, std::span<const Command>);

}  // namespace upkeep
}  // namespace pat::sim::army
