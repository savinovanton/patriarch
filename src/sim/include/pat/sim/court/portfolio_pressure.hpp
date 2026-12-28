#pragma once

#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>

namespace pat::sim {
class World;

namespace court {

/// Hundredths of a point. The effect on suspicion is calculated once for E10 and E12.
struct PortfolioPressure {
    std::int64_t pressure_x100 = 0;
    std::int32_t suspicion_x100 = 0;
};

[[nodiscard]] PortfolioPressure portfolio_pressure(const World& world,
                                                   DynastyId dynasty,
                                                   const PortfolioRules& rules,
                                                   economy::Breakdown* pressure = nullptr,
                                                   economy::Breakdown* suspicion = nullptr);
}  // namespace court
}  // namespace pat::sim
