#include "pat/sim/ai/dynasty_agent.hpp"

#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/reasons.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <tuple>

namespace pat::sim::ai::runtime {
Plan* PassContext::quoted(std::uint64_t object, CommandType tag) {
    for (auto& plan : quotes) {
        if (plan.assessment && plan.assessment->object == object &&
            plan.assessment->tag == static_cast<std::uint16_t>(tag)) {
            return &plan;
        }
    }
    return nullptr;
}

DecisionRules PassContext::decision_rules() const {
    const auto row = view.agent();
    return {rules, row ? row->archetype : Archetype::Ambitious, view.difficulty(), pass_seed};
}

bool PassContext::cooling_down(GoalKind goal, std::uint64_t object) const {
    return view.cooling_down(goal, object) || std::ranges::any_of(cooldowns, [&](const auto& pending) {
               return pending.goal == goal && pending.object == object && pending.until > view.today();
           });
}

void defer_study(const PassContext& context, PlanFrame& frame, PlannerId planner, GoalKind goal) {
    // The survey has not selected a goal yet. Hold the two earlier domains' object keys, never
    // prices or pointers. Their planners check these objects again in the next snapshot.
    const auto& family = context.shortlist[static_cast<std::size_t>(PlannerId::Dynasty) - 1];
    const auto& court = context.shortlist[static_cast<std::size_t>(PlannerId::Court) - 1];
    frame.planner = planner;
    frame.goals[0] = static_cast<std::uint8_t>(goal);
    frame.step = kSurveyStep;
    frame.best_key = family ? family->object : 0;
    frame.best_tag = family ? family->tag : 0;
    frame.best_score = 0;
    frame.cursor = court ? court->object : 0;
}

void finish_survey(PlanFrame& frame) {
    // The survey has not spent any attention or chosen the final goal order.
    frame.planner = PlannerId::None;
    frame.goals = {};
    frame.step = 0;
    frame.best_score = 0;
    frame.best_tag = 0;
    frame.best_key = 0;
    frame.cursor = 0;
}

void rank_candidate(const DecisionRules& input,
                    std::uint16_t available,
                    std::int32_t net,
                    Candidate candidate,
                    PlanFrame& frame) {
    candidate.cost.ap = attention_cost(input.rules.command_costs, static_cast<CommandType>(candidate.tag));
    if (candidate.cost.ap > available) {
        return;
    }
    const auto score = candidate_score(input, net, candidate);
    if (better_candidate(score, candidate.object, candidate.tag, frame)) {
        frame.best_key = candidate.object;
        frame.best_tag = candidate.tag;
        frame.best_score = score;
    }
}

Utility
rate_goal(const PassContext& context, GoalKind goal, const GoalFacts& facts, economy::Breakdown* breakdown) {
    const auto previous = context.view.prior_goal(goal);
    const bool current = previous && (previous->flags & kGoalCurrent) != 0;
    const auto bias = previous && previous->bias_until > context.view.today() ? previous->bias_pm : 0;
    return goal_utility(context.decision_rules(),
                        goal,
                        factors(goal, context.rules.goals, facts),
                        facts.costs[goal_index(goal)],
                        bias,
                        current,
                        breakdown);
}

bool admits_goal(const PassContext& context, GoalKind goal, Utility utility, bool committed) {
    return context.allows(goal) && (committed || utility.net > context.rules.goals.min_utility);
}

bool PlannerRegistry::add(std::unique_ptr<Planner> planner) {
    if (!planner) {
        return false;
    }
    const auto index = static_cast<std::size_t>(planner->id());
    if (index == 0 || index >= entries_.size() || entries_[index] || planner->goals().empty()) {
        return false;
    }
    entries_[index] = std::move(planner);
    return true;
}

Planner* PlannerRegistry::find(PlannerId id) const {
    const auto index = static_cast<std::size_t>(id);
    return index < entries_.size() ? entries_[index].get() : nullptr;
}

namespace {
bool defer_until(PassContext& context, GoalKind goal, std::uint64_t object, Date until) {
    const auto today = context.view.today();
    if (!is_sane_date(until) || until <= today) {
        return false;
    }
    for (auto& pending : context.cooldowns) {
        if (pending.goal == goal && pending.object == object) {
            pending.until = std::max(pending.until, until);
            return true;
        }
    }
    if (context.cooldowns.size() >= 8) {
        return false;
    }
    context.cooldowns.push_back({context.view.viewer(), goal, object, until});
    return true;
}
}  // namespace

bool defer_object(PassContext& context, GoalKind goal, std::uint64_t object, int days, Date since) {
    if (days <= 0 || !object_key_well_formed(object)) {
        return false;
    }
    const auto input = context.decision_rules();
    const auto& archetype = input.rules.archetypes[static_cast<std::size_t>(input.archetype) - 1];
    const auto& difficulty = input.rules.difficulty[static_cast<std::size_t>(input.difficulty) - 1];
    const auto duration = economy::mul_permille(economy::mul_permille(days, archetype.forgiveness_pm),
                                                difficulty.forgiveness_pm);
    if (duration > std::numeric_limits<int>::max() - kSaneDateLimit) {
        return false;
    }
    const auto today = context.view.today();
    const auto from = since == kNoDate ? today : since;
    if (!is_sane_date(from) || from > today) {
        return false;
    }
    const auto until = from + static_cast<int>(std::max<std::int64_t>(1, duration));
    return defer_until(context, goal, object, until);
}

namespace {
struct Choice {
    Goal row;
    std::int32_t priority = 0;
    bool fixed = false;
    LogEntry explanation;
};
bool prefer(const Choice& a, const Choice& b) {
    const auto key = [](const Choice& c) {
        return std::tuple((c.row.flags & kGoalCommitted) == 0, !c.fixed, -c.priority, c.row.goal);
    };
    return key(a) < key(b);
}

void note(PassContext& context, GoalKind goal, Outcome outcome, std::uint16_t reason, std::uint64_t key = 0) {
    LogEntry entry;
    entry.dynasty = context.view.viewer();
    entry.goal = static_cast<std::uint8_t>(goal);
    entry.date = context.view.today();
    entry.outcome = outcome;
    entry.reason = reason;
    entry.object = key;
    entry.utility = context.ratings[goal_index(goal)].net;
    context.explanations.push_back(entry);
}

bool handles(const Planner& planner, GoalKind goal) {
    const auto supported = planner.goals();
    return std::ranges::find(supported, goal) != supported.end();
}
}  // namespace

void DynastyAgent::perceive(PassContext& context, Knowledge& knowledge) {
    knowledge.facts = context.view.goal_facts();
    for (std::uint8_t id = 1; id <= kLastPlannerId; ++id) {
        if (auto* planner = planners_.find(static_cast<PlannerId>(id))) {
            planner->opportunities(context.view, context.rules, knowledge.facts);
        }
    }
}

StepResult DynastyAgent::survey(PassContext& context, Knowledge& knowledge, PlanFrame& frame) {
    // When the command itself was deferred, the winning object and score are already in the frame.
    if (frame.goals[0] != 0 && (frame.step & kSurveyStep) == 0) {
        return StepResult::Nothing;
    }
    for (std::uint8_t id = 1; id <= kLastPlannerId; ++id) {
        auto* planner = planners_.find(static_cast<PlannerId>(id));
        if (!planner) {
            continue;
        }
        const auto result = planner->survey(context, knowledge.facts, frame);
        if (result == StepResult::NeedMoreBudget) {
            note(context, static_cast<GoalKind>(frame.goals[0]), Outcome::Deferred, 5);
            return result;
        }
    }
    return StepResult::Done;
}

void DynastyAgent::deliberate(PassContext& context, const Knowledge& knowledge, GoalSet& goals) {
    const auto today = context.view.today();
    const auto& rules = context.rules;
    const auto& facts = knowledge.facts;
    std::vector<Choice> choices;
    choices.reserve(kLastGoalKind);
    goals.clear();
    for (std::uint8_t number = 1; number <= kLastGoalKind; ++number) {
        const auto goal = static_cast<GoalKind>(number);
        const auto previous = context.view.prior_goal(goal);
        const bool current = previous && (previous->flags & kGoalCurrent) != 0;
        economy::Breakdown breakdown;
        const auto utility = rate_goal(context, goal, facts, &breakdown);
        context.ratings[goal_index(goal)] = utility;
        bool committed = context.commitment.goal == number;
        if (committed) {
            const auto& lock = context.commitment;
            const auto floor = economy::mul_permille(lock.utility, rules.commitment.floor_pm);
            if (today - lock.since >= rules.commitment.max_days || utility.net < floor ||
                !context.view.commitment_active(lock.object)) {
                note(context, goal, Outcome::GoalChanged, 13, lock.object);
                context.commitment = {};
                committed = false;
            }
        }
        if (!admits_goal(context, goal, utility, committed)) {
            continue;
        }
        Choice choice;
        choice.row.dynasty = context.view.viewer();
        choice.row.goal = goal;
        choice.row.flags = committed ? kGoalCurrent | kGoalCommitted : kGoalCurrent;
        choice.row.held_since = current ? previous->held_since : today;
        choice.row.utility = utility.net;
        choice.priority = utility.rank;
        choice.fixed = current && today - previous->held_since < rules.hysteresis.min_hold_days;
        choice.explanation.dynasty = choice.row.dynasty;
        choice.explanation.date = today;
        choice.explanation.goal = number;
        choice.explanation.utility = utility.rank;
        choice.explanation.outcome = current || committed ? Outcome::Held : Outcome::GoalChanged;
        choice.explanation.reason = committed ? 7 : current ? 11 : 10;
        choice.explanation.top = top_terms(breakdown);
        choices.push_back(choice);
    }
    std::ranges::sort(choices, prefer);
    const std::size_t limit = context.tier == 1 ? kFrameGoals : 1;
    for (const auto& choice : choices) {
        goals.push_back(choice.row);
        context.explanations.push_back(choice.explanation);
        if (goals.size() == limit) {
            break;
        }
    }
    if (goals.empty()) {
        LogEntry declined;
        declined.dynasty = context.view.viewer();
        declined.date = today;
        declined.outcome = Outcome::Declined;
        declined.reason = 12;
        context.explanations.push_back(declined);
    }
}

namespace {
std::optional<Plan>
reconstruct(const PlannerRegistry& planners, PassContext& context, GoalKind goal, const PlanFrame& frame) {
    const auto& view = context.view;
    if (!frame.best_key || frame.best_score <= 0 || view.cooling_down(goal, frame.best_key)) {
        return std::nullopt;
    }
    const auto tag = static_cast<CommandType>(frame.best_tag);
    if (auto* priced = context.quoted(frame.best_key, tag)) {
        auto saved = std::move(*priced);
        priced->assessment.reset();
        if (type_of(Command{view.viewer(), saved.payload}) == tag)
            return saved;
        return std::nullopt;
    }
    for (std::uint8_t id = 1; id <= kLastPlannerId; ++id) {
        const auto* planner = planners.find(static_cast<PlannerId>(id));
        if (!planner || !handles(*planner, goal)) {
            continue;
        }
        auto plan = planner->materialize(view, goal, frame.best_key, tag);
        if (plan && type_of(Command{view.viewer(), plan->payload}) == tag) {
            return plan;
        }
    }
    return std::nullopt;
}

void advance(PlanFrame& frame) {
    ++frame.goal_index;
    frame.planner = PlannerId::None;
    frame.cursor = 0;
    frame.step = 0;
    frame.best_score = 0;
    frame.best_key = 0;
    frame.best_tag = 0;
}
}  // namespace

StepResult DynastyAgent::act(PassContext& context, const GoalSet& goals, PlanFrame& frame) {
    const auto today = context.view.today();
    const bool resumed = frame.started != kNoDate && frame.started < today;
    if (resumed) {
        // Deliberation refreshes the scores, but an unfinished pass retains its original goal order.
        std::erase_if(context.explanations, [](const LogEntry& entry) { return entry.reason != 13; });
    }
    while (frame.goal_index < goals.size()) {
        const auto goal = goals[frame.goal_index].goal;
        const auto number = static_cast<std::uint8_t>(goal);
        // Higher priorities draw first. Only the cost of an actual command reduces the next allowance.
        context.goal_ap = context.out.available();
        for (std::uint8_t id = 1; id <= kLastPlannerId; ++id) {
            const auto domain = static_cast<PlannerId>(id);
            if (domain < frame.planner) {
                continue;
            }
            auto* planner = planners_.find(domain);
            if (!planner || !handles(*planner, goal)) {
                continue;
            }
            if (domain != frame.planner) {
                frame.planner = domain;
                frame.step = 0;
                frame.cursor = 0;
            }
            if (planner->step(context, goal, frame) == StepResult::NeedMoreBudget) {
                note(context, goal, Outcome::Deferred, 5);
                return StepResult::NeedMoreBudget;
            }
        }
        auto plan = reconstruct(planners_, context, goal, frame);
        if (!plan) {
            note(context, goal, Outcome::Skipped, 3);
        } else {
            const auto result =
                context.out.emit(std::move(plan->payload),
                                 number,
                                 frame.best_key,
                                 {},
                                 resumed,
                                 plan->detail.has_value(),
                                 plan->payment.value_or(plan->assessment ? plan->assessment->cost.loss : 0),
                                 plan->reserve);
            if (result == EmitResult::NeedMoreBudget) {
                note(context, goal, Outcome::Deferred, 5);
                return StepResult::NeedMoreBudget;
            }
            if (result == EmitResult::Issued && plan->assessment) {
                auto& assessment = *plan->assessment;
                assessment.cost.ap =
                    attention_cost(context.rules.command_costs, static_cast<CommandType>(frame.best_tag));
                economy::Breakdown breakdown;
                const auto utility = candidate_score(
                    context.decision_rules(), goals[frame.goal_index].utility, assessment, &breakdown);
                context.log.explain_issued(utility, top_terms(breakdown));
            }
            if (result == EmitResult::Issued && plan->cooldown) {
                const auto& limit = *plan->cooldown;
                (void)defer_until(context, limit.goal, limit.object, limit.until);
            }
            if (result == EmitResult::Issued && plan->detail) {
                auto& detail = *plan->detail;
                detail.dynasty = context.view.viewer();
                detail.date = today;
                detail.goal = number;
                (void)context.log.append(detail);
            }
            if (result == EmitResult::Issued && plan->starts_commitment && !context.commitment.goal) {
                context.commitment = {number, frame.best_key, today, goals[frame.goal_index].utility};
            }
        }
        advance(frame);
    }
    return context.out.issued() ? StepResult::Done : StepResult::Nothing;
}

void DynastyAgent::explain(PassContext& context, const PlanFrame&) const {
    for (const auto& entry : context.explanations) {
        if (!context.log.append(entry)) {
            break;
        }
    }
}
}  // namespace pat::sim::ai::runtime
