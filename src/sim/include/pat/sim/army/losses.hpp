#pragma once

#include "pat/sim/army/tables.hpp"

namespace pat::sim::army {

/// Shared supply/battle casualty allocation (army-model sections 9.2 and 9.3).
/// Requires validated branch vulnerabilities. Uses size * vulnerability weights, largest
/// remainders with lower branch indices first, and redistributes losses exceeding a branch's men.
/// The returned total is min(total, army_size(comp)); no branch loses more than it contains.
[[nodiscard]] Composition
distribute_losses(const ArmyRules&, const Composition&, std::uint32_t total) noexcept;

/// The same allocation for totals wider than u32, capped to the composition's actual size.
[[nodiscard]] Composition
distribute_total_losses(const ArmyRules&, const Composition&, std::uint64_t total) noexcept;

}  // namespace pat::sim::army
