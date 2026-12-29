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
};

/// Pure forecast for an idle army or a hypothetical newly raised unit in a province.
/// Uses current passage permissions and edge departure seasons, including live route
/// page renewals. Supply includes march drain only; future world changes are not projected.
/// Invalid input, an unauthorized/unreachable route or date overflow returns nullopt.
[[nodiscard]] std::optional<MarchForecast>
march_forecast(const World&, const ArmyRules&, const Routes&, const Army&, ProvinceId target, Date departure);

}  // namespace army
}  // namespace pat::sim
