#include "pat/sim/court/portfolio_pressure.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace pat::sim::court {

PortfolioPressure portfolio_pressure(const World& world,
                                     DynastyId dynasty,
                                     const PortfolioRules& rules,
                                     economy::Breakdown* pressure,
                                     economy::Breakdown* suspicion) {
    std::int64_t seats = 0, courses = 0, orders = 0, count = 0;
    for (const auto& seat : world.court().portfolios) {
        if (seat.controller != dynasty || seat.state == PortfolioState::Rollback)
            continue;
        const auto* def = rules.find(seat.type);
        if (!def || seat.course >= def->courses.size())
            continue;
        const auto power =
            seat.state == PortfolioState::Active ? economy::kPermilleOne : rules.inertia_power_permille;
        seats += std::int64_t{def->weight} * 100 * power / economy::kPermilleOne;
        courses += def->courses[seat.course].noise_x100;
        ++count;
    }
    const auto extra =
        seats * rules.convexity_permille * std::max<std::int64_t>(0, count - 1) / economy::kPermilleOne;
    for (const auto& issued : world.court().orders) {
        if (issued.issuer != dynasty)
            continue;
        const auto age = world.today().days() - issued.date.days();
        if (age >= 0 && age < rules.heat_days)
            orders += std::int64_t{issued.noise_x100} * (rules.heat_days - age) / rules.heat_days;
    }
    const auto relief = world.court_favor_x100(dynasty) / 10;
    const auto total = seats + extra + courses + orders - relief;
    const auto excess = std::max<std::int64_t>(0, total - rules.pressure_free * 100);
    const auto delta = std::min<std::int64_t>(
        rules.suspicion_month_cap * 100, excess * rules.suspicion_per_pt_permille / economy::kPermilleOne);
    if (pressure) {
        pressure->begin(14800, economy::Unit::Hundredths, total);
        pressure->add_term(economy::kRootNode, 14801, seats);
        pressure->add_term(economy::kRootNode, 14802, extra);
        pressure->add_term(economy::kRootNode, 14803, courses);
        pressure->add_term(economy::kRootNode, 14804, orders);
        pressure->add_term(economy::kRootNode, 14805, -relief);
    }
    if (suspicion)
        suspicion->begin(14806, economy::Unit::Hundredths, delta);
    return {total, static_cast<std::int32_t>(delta)};
}

}  // namespace pat::sim::court
