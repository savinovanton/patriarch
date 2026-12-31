#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/faith_planner.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::sim::ai::runtime {
namespace {
Plan quote(const FaithChoice& choice) {
    Plan result{choice.order, false, choice.assessment};
    result.detail = choice.detail;
    result.payment = choice.payment;
    return result;
}

bool discover(PassContext& context) {
    if (context.faith_orders)
        return true;
    if (!context.wu.try_spend(context.view.faith_work()))
        return false;
    context.faith_orders = context.view.faith_choices(&context.faith_notes);
    return true;
}

void collect_faith_opportunities(PassContext& context, GoalFacts& facts) {
    for (const auto& offer : *context.faith_orders) {
        const auto& candidate = offer.assessment;
        if (context.cooling_down(offer.goal, candidate.object) || candidate.cost.ap > context.out.available())
            continue;
        if (offer.goal == GoalKind::ProtectSelf) {
            facts.protection = true;
            facts.faith_protection_need =
                std::max(facts.faith_protection_need, std::min(1000, candidate.domain_pm));
        } else {
            facts.gift = true;
            facts.favor_x100 = std::min(facts.favor_x100, offer.favor_x100);
        }
        facts.costs[goal_index(offer.goal)] = candidate.cost;
    }
}
}  // namespace

std::span<const GoalKind> FaithPlanner::goals() const {
    static constexpr std::array supported{GoalKind::GainFavor, GoalKind::ProtectSelf};
    return supported;
}

StepResult FaithPlanner::survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    if (!context.view.faith_work())
        return StepResult::Nothing;
    if (!discover(context)) {
        defer_study(context, frame, id(), GoalKind::ProtectSelf);
        return StepResult::NeedMoreBudget;
    }
    collect_faith_opportunities(context, facts);
    finish_survey(frame);
    return StepResult::Done;
}

StepResult FaithPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    if (!context.allows(goal) || (goal != GoalKind::ProtectSelf && goal != GoalKind::GainFavor))
        return StepResult::Nothing;
    if (!context.faith_orders) {
        // A resumed command owns no priced snapshot. Refresh its facts and ratings after
        // the one paid discovery; a cached survey already supplied both to deliberation.
        if (!discover(context))
            return StepResult::NeedMoreBudget;
        auto facts = context.view.goal_facts();
        collect_faith_opportunities(context, facts);
        for (auto kind : goals())
            context.ratings[goal_index(kind)] = rate_goal(context, kind, facts);
    }
    if (const auto* chosen = rank_offers(context, goal, frame, *context.faith_orders)) {
        auto plan = quote(*chosen);
        plan.assessment->goal_net = context.ratings[goal_index(goal)].net;
        context.quotes.push_back(std::move(plan));
        return StepResult::Done;
    }
    const auto& note = context.faith_notes[goal == GoalKind::ProtectSelf ? 0 : 1];
    if (note.reason && std::ranges::none_of(context.explanations, [&](const auto& previous) {
            return previous.goal == note.goal && previous.reason == note.reason;
        }))
        context.explanations.push_back(note);
    return StepResult::Nothing;
}

std::optional<Plan>
FaithPlanner::materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const {
    if (view.cooling_down(goal, object))
        return std::nullopt;
    for (const auto& choice : view.faith_choices()) {
        if (choice.goal == goal && choice.assessment.object == object &&
            choice.assessment.tag == static_cast<std::uint16_t>(tag))
            return quote(choice);
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
