#include "pat/game/court_spending_view.hpp"

#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>

namespace pat::game {

ui::PetitionReview petition_review(const sim::InfluenceRules& rules, std::int32_t balance_x100) {
    ui::PetitionReview review;
    const auto per = rules.petition_x100_per_utility;
    const auto cap = rules.petition_max_utility;
    // Validated content bounds this product at 30,000 * 100.
    review.per_weight_x100 = per;
    review.max_spend_x100 = sim::petition_limit_x100(rules);
    int previous = -1;
    for (const auto weight : std::array{0, 1, 2, cap}) {
        if (weight <= previous || weight > cap) {
            continue;
        }
        const auto cost = per * weight;
        const auto missing = sim::influence_shortfall(balance_x100, cost);
        review.steps.push_back(
            {cost, weight, missing ? balance_x100 : balance_x100 - cost, missing, missing == 0, {}});
        previous = weight;
    }
    return review;
}

void set_order_price(ui::DepartmentOrder& order,
                     const sim::World& world,
                     sim::DynastyId house,
                     const sim::PortfolioOrderCost& price) {
    const auto account = sim::economy::AccountRef::of(house);
    order.cost = ui::DepartmentOrderAmounts{price.money_kop, price.influence_x100, price.favor_x100};
    const auto money_missing =
        price.money_kop > 0 && !sim::economy::can_afford(world, account, price.money_kop)
            ? sim::economy::saturating_sub(price.money_kop, world.treasury(account))
            : 0;
    order.shortfall =
        ui::DepartmentOrderAmounts{money_missing,
                                   sim::influence_shortfall(world, house, price.influence_x100),
                                   std::max(0, price.favor_x100 - world.court_favor_x100(house))};
}

}  // namespace pat::game
