#pragma once

#include "pat/sim/army/tables.hpp"

#include <cstdint>
#include <optional>

namespace pat::sim {
class World;

namespace army {
struct ArmyRules;
class Routes;

struct MarchForecast {
    std::int32_t days = 0;
    std::int32_t supply_x100 = 0;
    /// Remaining time of the already committed edge after the opening command boundary.
    /// Zero means that edge finishes at the boundary without an automatic onward departure.
    std::optional<std::int32_t> committed_days;
};

/// Pure forecast for an idle army, hypothetical recruits, or a marching army's replacement order.
/// Marching armies require departure == world.today()+1. The pending daily step and any automatic
/// onward departure under the old order happen before the replacement order at that boundary.
/// Uses current passage permissions and edge departure seasons, including live route
/// page renewals. Supply includes march drain only; future world changes are not projected.
/// Invalid input, an unauthorized/unreachable route or date overflow returns nullopt.
[[nodiscard]] std::optional<MarchForecast>
march_forecast(const World&, const ArmyRules&, const Routes&, const Army&, ProvinceId target, Date departure);

}  // namespace army
}  // namespace pat::sim
