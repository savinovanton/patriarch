#pragma once

#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/army/upkeep_terms.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/tables.hpp"

#include <optional>

namespace pat::sim {
class World;
}

namespace pat::sim::army {

/// Logical payer of a salaried unit. Levies and rebels have no payroll.
[[nodiscard]] std::optional<economy::AccountRef> upkeep_account(const Army& army) noexcept;

/// MIL-A5: positive monthly kopecks, sum(comp[k] * upkeep[k]) times the quality multiplier,
/// truncated once after summing the branches. Levies and armies without a crown/house payer are
/// free. Rules must be validated. The optional additive breakdown uses Kopecks throughout:
/// branch bases, then the quality delta with its multiplier in factor_permille.
[[nodiscard]] economy::Kopecks
army_upkeep(const ArmyRules& rules, const Army& army, economy::Breakdown* breakdown = nullptr);

/// Monthly army and owner-held fortress costs of the logical account. Army position, training and
/// rest do not change its payer. Fortresses use their province's income recipient; rebel-held
/// fortresses are free. Crown and house costs stay separate even when their treasuries share a row.
/// Returns zero without enabled armies/economy or for an unknown account. The breakdown aggregates
/// the same branch bases and per-army quality deltas, followed by fortress costs, so it remains
/// complete even for the maximum number of armies and fortresses.
[[nodiscard]] economy::Kopecks account_upkeep(const World& world,
                                              const ArmyRules& rules,
                                              economy::AccountRef account,
                                              economy::Breakdown* breakdown = nullptr);

}  // namespace pat::sim::army
