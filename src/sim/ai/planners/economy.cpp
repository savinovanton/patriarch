#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/economy_planner.hpp"
#include "pat/sim/ai/reasons.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace pat::sim::ai::runtime {
namespace {
constexpr auto kWealth = GoalKind::GrowWealth;
constexpr auto kOrder = GoalKind::KeepOrder;

bool investment(const EstateChoice& choice) {
    return choice.goal == kWealth &&
           (std::holds_alternative<cmd::RepayLoan>(choice.order) ||
            std::holds_alternative<cmd::AssignProvinceAdministrator>(choice.order) ||
            (std::holds_alternative<cmd::StartConstruction>(choice.order) && choice.monthly_gain > 0));
}

// Keep the receipt on the score used for this snapshot. A resumed pass may keep
// yesterday's goal order even when today's investment and tax priorities differ.
Candidate estate_assessment(const EstateChoice& offer, const Utility& rating) {
    auto candidate = offer.assessment;
    candidate.goal_net =
        offer.goal == kWealth && !investment(offer) ? rating.ordinary_net.value_or(rating.net) : rating.net;
    return candidate;
}

Plan quote(const EstateChoice& choice) {
    Plan result{choice.order, false, choice.assessment};
    result.payment = choice.payment;
    result.reserve = choice.reserve;
    if (std::holds_alternative<cmd::StartConstruction>(choice.order)) {
        // The extra receipt names the same province. Principal isn't a penalty in the utility.
        LogEntry detail;
        detail.outcome = Outcome::Held;
        detail.reason = 250;
        detail.object = choice.assessment.object;
        detail.utility = choice.assessment.domain_pm;
        economy::Breakdown terms;
        terms.begin(term::kDomain, economy::Unit::Score, detail.utility);
        terms.add_term(economy::kRootNode, term::kBuildCost, choice.payment);
        terms.add_term(economy::kRootNode, term::kBuildIncome, choice.monthly_gain);
        terms.add_term(economy::kRootNode, term::kBuildMonths, choice.months);
        detail.top = top_terms(terms);
        result.detail = detail;
    }
    return result;
}

// The survey has already paid for these quotes. Check the same score as step() before a
// long-payback investment can displace an actionable goal from the limited shortlist.
void confirm_wealth_opportunity(const PassContext& context, GoalFacts& facts) {
    if (!facts.investment)
        return;

    const auto rating = rate_goal(context, kWealth, facts);
    const auto input = context.decision_rules();
    bool ordinary = false;
    for (const auto& offer : *context.estates) {
        if (offer.goal != kWealth || context.cooling_down(kWealth, offer.assessment.object))
            continue;
        PlanFrame check{};
        rank_candidate(input, context.out.available(), rating.net, estate_assessment(offer, rating), check);
        if (!check.best_key)
            continue;
        if (investment(offer))
            return;
        ordinary = true;
    }

    // A tax change or loan must earn the slot at its own, unboosted priority.
    facts.investment = false;
    if (!ordinary) {
        facts.payback_months = 0;
        facts.costs[goal_index(kWealth)] = {};
    }
}

void opportunities_for_pass(PassContext& context, GoalFacts& facts) {
    auto& offers = context.estates.emplace(context.view.survey_estates(facts));
    facts.tax_relief = false;
    facts.policy_pressure_pm = 0;
    facts.investment = false;
    facts.payback_months = 0;
    for (const auto& offer : offers) {
        const auto& candidate = offer.assessment;
        if (context.cooling_down(offer.goal, candidate.object) || candidate.cost.ap > context.out.available())
            continue;
        if (investment(offer))
            facts.investment = true;
        if (offer.goal == kOrder) {
            facts.policy_pressure_pm = std::max(facts.policy_pressure_pm, offer.pressure_pm);
            facts.tax_relief = true;
            if (!facts.militia && facts.attack_pm < context.rules.goals.attack_probability_min_pm)
                facts.costs[goal_index(kOrder)] = candidate.cost;
        } else if (offer.months > 0 && (!facts.payback_months || offer.months < facts.payback_months ||
                                        (offer.months == facts.payback_months &&
                                         candidate.cost.ap < facts.costs[goal_index(kWealth)].ap))) {
            facts.payback_months = offer.months;
            facts.costs[goal_index(kWealth)] = candidate.cost;
        }
    }
    confirm_wealth_opportunity(context, facts);
}

void defer_study(const PassContext& context, PlanFrame& frame) {
    // The survey has not selected a goal yet. Hold the two earlier domains' object keys, never
    // prices or pointers. Their planners check these objects again in the next snapshot.
    const auto& family = context.shortlist[static_cast<std::size_t>(PlannerId::Dynasty) - 1];
    const auto& court = context.shortlist[static_cast<std::size_t>(PlannerId::Court) - 1];
    frame.planner = PlannerId::Economy;
    frame.goals[0] = static_cast<std::uint8_t>(kWealth);
    frame.step = kSurveyStep;
    frame.best_key = family ? family->object : 0;
    frame.best_tag = family ? family->tag : 0;
    frame.best_score = 0;
    frame.cursor = court ? court->object : 0;
}
}  // namespace

std::span<const GoalKind> EconomyPlanner::goals() const {
    static constexpr std::array supported{kWealth, kOrder};
    return supported;
}

StepResult EconomyPlanner::survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    if (!context.allows(kWealth) || !context.out.available())
        return StepResult::Nothing;
    const auto cost = context.view.estate_work();
    if (!context.wu.try_spend(cost)) {
        defer_study(context, frame);
        return StepResult::NeedMoreBudget;
    }
    opportunities_for_pass(context, facts);
    finish_survey(frame);
    return context.estates->empty() ? StepResult::Nothing : StepResult::Done;
}

StepResult EconomyPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    if (!context.allows(goal) || (goal != kWealth && goal != kOrder))
        return StepResult::Nothing;
    if (!context.estates) {
        // An action can be resumed on a later day after the opportunity survey. Charge once for
        // the new snapshot and never execute a stale price, even when the object still exists.
        if (!context.wu.try_spend(context.view.estate_work()))
            return StepResult::NeedMoreBudget;
        auto facts = context.view.goal_facts();
        opportunities_for_pass(context, facts);
        for (auto kind : goals())
            context.ratings[goal_index(kind)] = rate_goal(context, kind, facts);
    } else if (!cache_) {
        context.estates = context.view.estate_choices(context.view.goal_facts());
    }
    if (frame.cursor && frame.best_key == frame.cursor) {
        // Retire only our prior winner. A new estate may have become a better investment.
        frame.best_key = 0;
        frame.best_tag = 0;
        frame.best_score = 0;
        frame.cursor = 0;
    }
    const EstateChoice* chosen = nullptr;
    std::optional<std::int32_t> chosen_net;
    for (const auto& offer : *context.estates) {
        if (offer.goal != goal || context.cooling_down(goal, offer.assessment.object))
            continue;
        const auto candidate = estate_assessment(offer, context.ratings[goal_index(goal)]);
        rank_candidate(context.decision_rules(),
                       context.goal_ap,
                       context.ratings[goal_index(goal)].net,
                       candidate,
                       frame);
        if (frame.best_key == candidate.object && frame.best_tag == candidate.tag) {
            chosen = &offer;
            chosen_net = candidate.goal_net;
        }
    }
    if (!chosen)
        return StepResult::Nothing;
    frame.cursor = chosen->assessment.object;
    auto plan = quote(*chosen);
    plan.assessment->goal_net = chosen_net;
    context.quotes.push_back(std::move(plan));
    return StepResult::Done;
}

std::optional<Plan>
EconomyPlanner::materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const {
    if (view.cooling_down(goal, object))
        return std::nullopt;
    for (const auto& offer : view.estate_choices(view.goal_facts())) {
        if (offer.goal == goal && offer.assessment.object == object &&
            offer.assessment.tag == static_cast<std::uint16_t>(tag))
            return quote(offer);
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
