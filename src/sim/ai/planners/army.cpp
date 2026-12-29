#include "pat/sim/ai/army_planner.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/economy/money.hpp"

#include <algorithm>
#include <array>
#include <variant>

namespace pat::sim::ai::runtime {
namespace {
constexpr auto kOrder = GoalKind::KeepOrder;
constexpr auto kFavor = GoalKind::GainFavor;
constexpr auto kProtect = GoalKind::ProtectSelf;

Plan quote(const ArmyChoice& choice) {
    return {choice.order, false, choice.assessment};
}

void opportunities_for_pass(PassContext& context, GoalFacts& facts) {
    auto& offers = context.army_orders.emplace(context.view.army_choices());
    bool military = false;
    for (const auto& offer : offers) {
        const auto& candidate = offer.assessment;
        if (!context.allows(offer.goal) || candidate.cost.ap > context.out.available() ||
            context.cooling_down(offer.goal, candidate.object))
            continue;
        auto& cost = facts.costs[goal_index(offer.goal)];
        if (offer.goal != kOrder) {
            // One call, one motive. The same regiment cannot earn a second order for another goal.
            facts.service = true;
            cost = candidate.cost;
            continue;
        }
        if (!military || candidate.cost.ap < cost.ap)
            cost = candidate.cost;
        military = true;
        if (std::holds_alternative<cmd::DisbandArmy>(offer.order)) {
            // All the men in this temporary levy are free to return home. The house need not
            // wait for another revolt to consider releasing them.
            facts.militia = true;
            facts.policy_pressure_pm = economy::kPermilleOne;
        } else {
            // Proposals are limited to uprisings and captured forts on the house's own land.
            facts.rebels = true;
            if (std::holds_alternative<cmd::RaiseArmy>(offer.order))
                facts.militia = true;
            else
                facts.attack_pm = std::max(facts.attack_pm, candidate.domain_pm);
        }
    }
}

bool study(PassContext& context, GoalFacts& facts) {
    const auto work = context.view.army_work();
    if (!work) {
        context.army_orders.emplace();
        return true;
    }
    if (!context.wu.try_spend(work))
        return false;
    opportunities_for_pass(context, facts);
    return true;
}
}  // namespace

std::span<const GoalKind> ArmyPlanner::goals() const {
    static constexpr std::array supported{kOrder, kFavor, kProtect};
    return supported;
}

StepResult ArmyPlanner::survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    if (!study(context, facts)) {
        defer_study(context, frame, id(), context.allows(kOrder) ? kOrder : kProtect);
        return StepResult::NeedMoreBudget;
    }
    finish_survey(frame);
    return context.army_orders->empty() ? StepResult::Nothing : StepResult::Done;
}

StepResult ArmyPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    if (!context.allows(goal))
        return StepResult::Nothing;
    if (!context.army_orders) {
        // A saved action does not carry a snapshot. A march may have arrived, a levy may have
        // expired or a target may be peaceful by the time the house has work units again.
        auto facts = context.view.goal_facts();
        if (!study(context, facts))
            return StepResult::NeedMoreBudget;
        for (auto kind : goals())
            context.ratings[goal_index(kind)] = rate_goal(context, kind, facts);
    }
    const auto* chosen = rank_offers(context, goal, frame, *context.army_orders);
    if (!chosen)
        return StepResult::Nothing;
    context.quotes.push_back(quote(*chosen));
    return StepResult::Done;
}

std::optional<Plan>
ArmyPlanner::materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const {
    if (view.cooling_down(goal, object))
        return std::nullopt;
    for (const auto& choice : view.army_choices()) {
        if (choice.goal == goal && choice.assessment.object == object &&
            choice.assessment.tag == static_cast<std::uint16_t>(tag))
            return quote(choice);
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
