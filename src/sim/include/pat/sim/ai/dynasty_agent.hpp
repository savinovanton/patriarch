#pragma once

#include "pat/sim/ai/agent.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/command.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <span>

namespace pat::sim::ai::runtime {
struct Plan {
    CommandPayload payload;
    bool starts_commitment = false;
};

/// Independent domains enumerate objects in key order. An interrupted scan owns no pointers into
/// the simulation. The winning command is reconstructed by key, including after a saved partial pass.
class Planner {
public:
    virtual ~Planner() = default;
    [[nodiscard]] virtual PlannerId id() const = 0;
    [[nodiscard]] virtual std::span<const GoalKind> goals() const = 0;
    virtual void opportunities(const AiView&, const AiRules&, GoalFacts&) const {}
    [[nodiscard]] virtual StepResult step(PassContext&, GoalKind, PlanFrame&) = 0;
    [[nodiscard]] virtual std::optional<Plan>
    materialize(const AiView&, GoalKind, std::uint64_t object, CommandType tag) const = 0;
};

class PlannerRegistry {
public:
    [[nodiscard]] bool add(std::unique_ptr<Planner> planner);
    [[nodiscard]] Planner* find(PlannerId id) const;

private:
    std::array<std::unique_ptr<Planner>, kLastPlannerId + 1> entries_;
};

/// One object per step. Charge before calling the domain evaluator; false leaves the cursor
/// on the previous object so the planner can immediately return NeedMoreBudget.
template <class Evaluate>
[[nodiscard]] bool consider(PassContext& context,
                            GoalKind goal,
                            PlanFrame& frame,
                            std::uint64_t key,
                            std::uint32_t wu,
                            Evaluate&& evaluate) {
    if (key <= frame.cursor) {
        return true;
    }
    if (context.view.cooling_down(goal, key)) {
        frame.cursor = key;
        return true;
    }
    if (!context.wu.try_spend(wu)) {
        return false;
    }
    frame.cursor = key;
    auto candidate = evaluate();
    if (!candidate) {
        return true;
    }
    candidate->object = key;
    candidate->cost.ap =
        attention_cost(context.rules.command_costs, static_cast<CommandType>(candidate->tag));
    if (candidate->cost.ap > context.goal_ap) {
        return true;
    }
    const auto score =
        candidate_score(context.decision_rules(), context.ratings[goal_index(goal)].net, *candidate);
    if (better_candidate(score, key, candidate->tag, frame)) {
        frame.best_key = key;
        frame.best_tag = candidate->tag;
        frame.best_score = score;
    }
    return true;
}

/// Record an explicit refusal without conflating it with a shared-validation command race.
[[nodiscard]] bool defer_object(PassContext& context, GoalKind goal, std::uint64_t object, int days);

class DynastyAgent final : public Agent {
public:
    explicit DynastyAgent(PlannerRegistry planners = {}) : planners_(std::move(planners)) {}
    [[nodiscard]] AgentKind kind() const override { return AgentKind::Dynasty; }
    void perceive(PassContext&, Knowledge&) override;
    void deliberate(PassContext&, const Knowledge&, GoalSet&) override;
    [[nodiscard]] StepResult act(PassContext&, const GoalSet&, PlanFrame&) override;
    void explain(PassContext&, const PlanFrame&) const override;

private:
    PlannerRegistry planners_;
};
}  // namespace pat::sim::ai::runtime
