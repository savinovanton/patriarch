#pragma once

#include "pat/sim/army/front.hpp"

#include <vector>

namespace pat::sim::army {
class Routes;
}

namespace pat::sim::army::front {

struct Projection {
    Front row;
    std::vector<Army> units;
};

/// Shared front snapshot after earlier movement/battle/supply/pay receipts and queued
/// contingent/front orders. Date is the command application date. Uses only issued
/// monthly receipts: no random draw or speculative monthly losses.
[[nodiscard]] Projection
projected_forces(const World&, const ArmyRules&, const Routes*, std::span<const Command>, Date);

/// Forces borrow rows from the supplied projection, which must outlive the result.
[[nodiscard]] std::vector<FrontForce> contingent(const World&, const Front&, std::span<const Army>);

/// Use the actual unit at the command boundary or its projection through earlier orders.
void check_contingent(const World&, const ArmyRules&, const Army&, Date, Denials&);
void deploy(Army&, const cmd::AssignToFront&);
void bring_home(Army&, const ArmyRules&, Date);

}  // namespace pat::sim::army::front
