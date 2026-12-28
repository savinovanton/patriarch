#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"

#include <algorithm>
#include <array>

namespace pat::sim::ai::runtime {
namespace {
constexpr auto kGoal = GoalKind::SecureLine;
constexpr auto kSlot = static_cast<std::size_t>(PlannerId::Dynasty) - 1;
constexpr auto kEnvoy = CommandType::SendMarriageEnvoy;

Candidate marriage(const AiView& view, const MatchProspect& row) {
    const auto& rules = view.ai_rules();
    const auto agent = view.agent();
    const auto bonus = row.same_faith && agent && agent->archetype == Archetype::Pious
                           ? rules.archetype_change.same_faith_bonus
                           : 0;
    return {object_key(ObjKind::Person, row.partner.value()),
            static_cast<std::uint16_t>(kEnvoy),
            match_opportunity(rules.goals, row.value) + bonus,
            false,
            row.player,
            {attention_cost(rules.command_costs, kEnvoy), row.cost}};
}

void remember_match(PassContext& context, GoalFacts& facts, const MatchProspect& row) {
    auto& choice = context.shortlist[kSlot];
    choice = marriage(context.view, row);
    facts.best_match = row.value;
    facts.costs[goal_index(kGoal)] = choice->cost;
}

bool awaiting_answer(PassContext& context, GoalFacts& facts) {
    auto& lock = context.commitment;
    if (lock.goal != static_cast<std::uint8_t>(kGoal) || object_kind(lock.object) != ObjKind::Person) {
        return false;
    }
    const CharacterId partner(object_id(lock.object));
    if (const auto pending = context.view.pending_match_value(partner)) {
        facts.best_match = *pending;
        return true;
    }
    if (const auto date = context.view.proposal_refused(partner); date && *date >= lock.since) {
        (void)defer_object(context, kGoal, lock.object, context.rules.cooldowns.marriage_refused_days, *date);
    }
    lock = {};
    return false;
}
StepResult scan_matches(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    auto& choice = context.shortlist[kSlot];
    choice.reset();
    if (awaiting_answer(context, facts)) {
        return StepResult::Done;
    }
    const auto& view = context.view;
    if (context.out.available() < attention_cost(context.rules.command_costs, kEnvoy)) {
        return StepResult::Nothing;
    }
    const auto cursor = frame.cursor ? CharacterId(object_id(frame.cursor)) : CharacterId{};
    const auto page = view.matches(context.wu, cursor, frame.step & (kSurveyStep - 1), context.tier == 2);
    const auto input = context.decision_rules();
    for (const auto& row : page.rows) {
        const auto candidate = marriage(view, row);
        if (!context.cooling_down(kGoal, candidate.object)) {
            rank_candidate(input, context.out.available(), 1000, candidate, frame);
        }
    }
    if (!page.complete) {
        frame.step = static_cast<std::uint16_t>(page.examined);
        frame.cursor = page.cursor.valid() ? object_key(ObjKind::Person, page.cursor.value()) : 0;
        return StepResult::NeedMoreBudget;
    }
    // A previous page may have found the winner before the pass was saved. Recheck that pair.
    if (frame.best_key && !context.cooling_down(kGoal, frame.best_key)) {
        const CharacterId partner(object_id(frame.best_key));
        const auto found = std::ranges::find(page.rows, partner, &MatchProspect::partner);
        const auto selected = found != page.rows.end() ? std::optional{*found} : view.match(partner);
        if (selected) {
            remember_match(context, facts, *selected);
            const auto utility = rate_goal(context, kGoal, facts);
            if (!admits_goal(context, kGoal, utility) || candidate_score(input, utility.net, *choice) <= 0) {
                choice.reset();
                facts.best_match = 0;
                facts.costs[goal_index(kGoal)] = {};
            }
        }
    }
    return choice ? StepResult::Done : StepResult::Nothing;
}

// The low steps 0..50 hold E8's examined count. Two distinct stages allow a
// suspended pass to resume household choices without rescanning the marriage market.
constexpr std::uint16_t kHeirStep = 1U << 14;
constexpr std::uint16_t kSchoolStep = kHeirStep + 1;

Candidate family_candidate(const AiView& view, CommandType tag, CharacterId id) {
    return {object_key(ObjKind::Person, id.value()),
            static_cast<std::uint16_t>(tag),
            1000,
            false,
            false,
            {attention_cost(view.ai_rules().command_costs, tag), 0}};
}

bool remember_order(PassContext& context, GoalFacts& facts, CommandType tag, CharacterId id) {
    const auto candidate = family_candidate(context.view, tag, id);
    if (context.out.available() < candidate.cost.ap || context.cooling_down(kGoal, candidate.object))
        return false;
    context.shortlist[kSlot] = candidate;
    facts.family_order = true;
    facts.costs[goal_index(kGoal)] = candidate.cost;
    return true;
}

StepResult scan_family(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    frame.step &= kSurveyStep - 1;
    if (frame.step < kHeirStep) {
        const auto result = scan_matches(context, facts, frame);
        if (result != StepResult::Nothing)
            return result;
        frame.cursor = 0;
        frame.best_key = 0;
        frame.best_tag = 0;
        frame.best_score = 0;
        frame.step = kHeirStep;
    }

    const auto& costs = context.rules.command_costs;
    if (frame.step == kHeirStep) {
        if (context.out.available() >= attention_cost(costs, CommandType::SetHeir)) {
            if (!context.wu.try_spend(static_cast<std::uint64_t>(context.rules.budget.object_wu)))
                return StepResult::NeedMoreBudget;
            if (const auto order = context.view.heir_order();
                order && remember_order(context, facts, CommandType::SetHeir, order->heir))
                return StepResult::Done;
        }
        frame.step = kSchoolStep;
    }
    if (context.out.available() < attention_cost(costs, CommandType::SetEducation))
        return StepResult::Nothing;
    auto cursor = frame.cursor ? CharacterId(object_id(frame.cursor)) : CharacterId{};
    for (;;) {
        CharacterId child;
        if (!context.view.next_pupil(context.wu, cursor, child)) {
            frame.cursor = cursor.valid() ? object_key(ObjKind::Person, cursor.value()) : 0;
            return StepResult::NeedMoreBudget;
        }
        if (!child.valid())
            return StepResult::Nothing;
        if (remember_order(context, facts, CommandType::SetEducation, child))
            return StepResult::Done;
    }
}
}  // namespace

std::span<const GoalKind> DynastyPlanner::goals() const {
    static constexpr std::array supported{kGoal};
    return supported;
}

StepResult DynastyPlanner::survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) {
    auto& choice = context.shortlist[kSlot];
    choice.reset();
    if (frame.planner > id()) {
        // A later opportunity scan was interrupted. Only revalidate our saved winner.
        if (!awaiting_answer(context, facts) && frame.best_key &&
            !context.cooling_down(kGoal, frame.best_key)) {
            const auto tag = static_cast<CommandType>(frame.best_tag);
            const CharacterId person(object_id(frame.best_key));
            if (tag == kEnvoy) {
                if (const auto row = context.view.match(person))
                    remember_match(context, facts, *row);
            } else if (materialize(context.view, kGoal, frame.best_key, tag)) {
                (void)remember_order(context, facts, tag, person);
            }
        }
        return choice ? StepResult::Done : StepResult::Nothing;
    }
    const auto result = scan_family(context, facts, frame);
    if (result == StepResult::NeedMoreBudget) {
        frame.planner = id();
        frame.goals[0] = static_cast<std::uint8_t>(kGoal);
        frame.step |= kSurveyStep;
    } else {
        finish_survey(frame);
    }
    return result;
}

StepResult DynastyPlanner::step(PassContext& context, GoalKind goal, PlanFrame& frame) {
    const auto& choice = context.shortlist[kSlot];
    if (goal != kGoal) {
        return StepResult::Nothing;
    }
    if (!choice && frame.started < context.view.today() && (!frame.best_key || frame.step != 0)) {
        // An earlier goal can suspend the action phase before this family choice is used.
        // Rebuild its transient shortlist with the same paid scan, retaining the action's goal order.
        auto facts = context.view.goal_facts();
        if (scan_family(context, facts, frame) == StepResult::NeedMoreBudget) {
            return StepResult::NeedMoreBudget;
        }
        context.ratings[goal_index(kGoal)] = rate_goal(context, kGoal, facts);
        frame.cursor = 0;
        frame.step = 0;
        frame.best_key = 0;
        frame.best_tag = 0;
        frame.best_score = 0;
    }
    if (!choice) {
        return StepResult::Nothing;
    }
    // The scan already charged the filter blocks and each evaluated pair.
    const auto ready = consider(context, goal, frame, choice->object, 0, [&] { return choice; });
    return ready ? StepResult::Done : StepResult::NeedMoreBudget;
}

std::optional<Plan>
DynastyPlanner::materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const {
    if (goal != kGoal || object_kind(object) != ObjKind::Person)
        return std::nullopt;
    const CharacterId person(object_id(object));
    if (tag == kEnvoy) {
        if (const auto row = view.match(person))
            return Plan{cmd::SendMarriageEnvoy{row->groom, row->bride, 0}, true, marriage(view, *row)};
    } else if (tag == CommandType::SetHeir) {
        if (const auto order = view.heir_order(); order && order->heir == person)
            return Plan{*order, false, family_candidate(view, tag, person)};
    } else if (tag == CommandType::SetEducation) {
        if (const auto order = view.education_order(person))
            return Plan{*order, false, family_candidate(view, tag, person)};
    }
    return std::nullopt;
}
}  // namespace pat::sim::ai::runtime
