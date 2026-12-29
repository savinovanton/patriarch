#pragma once

#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/supply_terms.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace pat::sim {
class World;
class Simulation;
struct Command;
}  // namespace pat::sim

namespace pat::sim::army {
class Routes;

/// Supply from productive groups, modified by terrain and access. M1 has no building
/// supply modifier. The value is an additive change to the neutral 1000 per mille.
struct SupplySource {
    std::uint32_t peasants = 0;
    std::uint32_t townsfolk = 0;
    std::uint32_t cossacks = 0;
    Terrain terrain = Terrain::Plain;
    std::int32_t relation_pm = 1000;
    std::int32_t building_supply_pm = 0;
};

struct SupplyPool {
    std::int64_t limit = 0;
    std::int64_t need = 0;
    std::int32_t cover_pm = 1000;
    std::int32_t shortage_pm = 0;
    std::int32_t attrition_ppm = 0;
    bool operator==(const SupplyPool&) const = default;
};

struct SupplyStep {
    Composition losses{};
    std::int32_t supply_x100 = 0;
    std::int32_t morale_x100 = 0;
    /// Forecast from today's stock at constant demand. -1 means no depletion.
    std::int32_t days_to_attrition = -1;
    std::int32_t days_to_morale_50 = -1;
    bool operator==(const SupplyStep&) const = default;
};

[[nodiscard]] std::int64_t supply_need(const ArmyRules&, const Composition&) noexcept;
[[nodiscard]] SupplyPool province_supply(const ArmyRules&,
                                         const SupplySource&,
                                         Date,
                                         std::int64_t need,
                                         economy::Breakdown* limit = nullptr,
                                         economy::Breakdown* attrition = nullptr);
[[nodiscard]] SupplyStep supply_step(const ArmyRules&, const SupplyPool&, const Army&) noexcept;
/// Accumulate a single shared pool across all armies standing here. The tooltip
/// and daily pass use the same province inputs and arithmetic.
[[nodiscard]] SupplyPool province_supply(const World&,
                                         const ArmyRules&,
                                         const Routes&,
                                         ProvinceId,
                                         economy::Breakdown* limit = nullptr,
                                         economy::Breakdown* attrition = nullptr);

/// Provincial allocation including an arriving unit. A survivor can have fewer men than
/// its stored row while a sequence of battles is still being decided.
[[nodiscard]] SupplyPool arrival_supply(const World&,
                                        const ArmyRules&,
                                        const Routes&,
                                        const Army&,
                                        ProvinceId,
                                        economy::Breakdown* limit = nullptr,
                                        economy::Breakdown* attrition = nullptr);

/// Same provincial allocation at a forecast date; population and stationed troops stay fixed.
[[nodiscard]] SupplyPool arrival_supply(const World&,
                                        const ArmyRules&,
                                        const Routes&,
                                        const Army&,
                                        ProvinceId,
                                        Date,
                                        economy::Breakdown* limit = nullptr,
                                        economy::Breakdown* attrition = nullptr);

struct SupplyForecast {
    SupplyPool pool;
    SupplyStep next;
};

/// Preview one day at the destination with today's garrison, weather and stocks.
/// The selected army contributes exactly once even if already present. No march costs
/// or future changes of the garrison are projected by the supply system.
[[nodiscard]] std::optional<SupplyForecast> supply_forecast(const World&,
                                                            const ArmyRules&,
                                                            const Routes&,
                                                            ArmyId,
                                                            ProvinceId,
                                                            economy::Breakdown* limit = nullptr,
                                                            economy::Breakdown* attrition = nullptr);

/// Append changed rows only, returning the number of occupied districts processed.
std::size_t queue_supply(const World&, const ArmyRules&, const Routes&, std::vector<Command>& orders);
void install_army_supply_system(Simulation&);
}  // namespace pat::sim::army
