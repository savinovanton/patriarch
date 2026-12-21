#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/ui/court_dialogs.hpp"
#include "pat/ui/department_window.hpp"

#include <cstdint>

namespace pat::sim {
class World;
struct InfluenceRules;
struct PortfolioOrderCost;
}  // namespace pat::sim

namespace pat::game {

/// Options on the petition board: no backing, one and two utility points, and the maximum.
/// The host chooses how to file the petition. The review by itself never spends influence.
[[nodiscard]] ui::PetitionReview petition_review(const sim::InfluenceRules& rules, std::int32_t balance_x100);

/// Attach a quoted final price (including any fee) to the action and retain domain restrictions.
/// The order preview owns course, skill and loan modifiers.
void set_order_price(ui::DepartmentOrder& order,
                     const sim::World& world,
                     sim::DynastyId house,
                     const sim::PortfolioOrderCost& price);

}  // namespace pat::game
