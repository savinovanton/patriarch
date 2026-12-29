#pragma once

#include "pat/sim/army/siege_terms.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <span>
#include <vector>

namespace pat::sim::army {

struct SiegeWeek {
    Siege siege;
    Fortress fortress;
    bool capitulated = false;
    /// Casualties in the same order as the supplied armies; the caller applies them.
    std::vector<Composition> attacker_losses;
};

/// Pure weekly calculation using opening troops and defence, then stores and casualties.
/// Hunger uses the remaining stores; winter scales the casualty rate before truncating people.
/// Does not advance dates or perform retaking effects. Artillery and wall damage belong to T21.
/// The optional tree explains the applied progress gain in permille, capped at 1000 total progress.
[[nodiscard]] SiegeWeek siege_week(const ArmyRules&,
                                   const Siege&,
                                   const Fortress&,
                                   std::span<const Army> attackers,
                                   bool winter,
                                   economy::Breakdown* out = nullptr);

}  // namespace pat::sim::army
