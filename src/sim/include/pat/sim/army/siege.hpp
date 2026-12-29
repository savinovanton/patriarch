#pragma once

#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/siege_math.hpp"

#include <optional>

namespace pat::sim::army {
/// Check ownership and readiness against the same state as the actual order.
[[nodiscard]] Denials check_siege(const World&, DynastyId, const cmd::OrderSiege&);

/// Start the investment with the same leader and counters in previews and on the command boundary.
[[nodiscard]] Siege opening_siege(const Army& lead, ProvinceId province, Date date);

/// Preview using the current garrison and those units actually investing the fortress.
[[nodiscard]] std::optional<SiegeWeek>
siege_forecast(const World&, const ArmyRules&, SiegeId, economy::Breakdown* progress = nullptr);

/// Daily slot, after movement, battle and supply. No campaigns are opted in before T20.
void install_army_siege_system(Simulation&);
}  // namespace pat::sim::army
