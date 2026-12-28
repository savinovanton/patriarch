#pragma once

#include "pat/sim/ai/agent.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/command.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <span>

namespace pat::sim::ai::runtime {
/// Reserved phase of a planner's existing step field. The lower bits belong to its candidate scan.
inline constexpr std::uint16_t kSurveyStep = 1U << 15;

struct Plan {
    CommandPayload payload;
    bool starts_commitment = false;
    std::optional<Candidate> assessment{};
};

/// Independent domains enumerate objects in key order. An interrupted scan owns no pointers into
/// the simulation. The winning command is reconstructed by key, including after a saved partial pass.
class Planner {
public:
    virtual ~Planner() = default;
    [[nodiscard]] virtual PlannerId id() const = 0;
    [[nodiscard]] virtual std::span<const GoalKind> goals() const = 0;
    virtual void opportunities(const AiView&, const AiRules&, GoalFacts&) const {}
    [[nodiscard]] virtual StepResult survey(PassContext&, GoalFacts&, PlanFrame&) {
        return StepResult::Nothing;
    }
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

/// The same key order and attention gate apply to opportunity scans and final choices.
void rank_candidate(const DecisionRules& input,
                    std::uint16_t available,
                    std::int32_t net,
                    Candidate candidate,
                    PlanFrame& frame);

/// Apply the same current-goal bias and costs during deliberation and a resumed opportunity scan.
[[nodiscard]] Utility rate_goal(const PassContext& context,
                                GoalKind goal,
                                const GoalFacts& facts,
                                economy::Breakdown* breakdown = nullptr);

/// Deliberation and opportunity scans share the same admission threshold.
[[nodiscard]] bool
admits_goal(const PassContext& context, GoalKind goal, Utility utility, bool committed = false);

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
    if (context.cooling_down(goal, key)) {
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
    rank_candidate(
        context.decision_rules(), context.goal_ap, context.ratings[goal_index(goal)].net, *candidate, frame);
    return true;
}

/// Record an explicit refusal without conflating it with a shared-validation command race.
[[nodiscard]] bool
defer_object(PassContext& context, GoalKind goal, std::uint64_t object, int days, Date since = kNoDate);

class DynastyAgent final : public Agent {
public:
    explicit DynastyAgent(PlannerRegistry planners = {}) : planners_(std::move(planners)) {}
    [[nodiscard]] AgentKind kind() const override { return AgentKind::Dynasty; }
    void perceive(PassContext&, Knowledge&) override;
    [[nodiscard]] StepResult survey(PassContext&, Knowledge&, PlanFrame&) override;
    void deliberate(PassContext&, const Knowledge&, GoalSet&) override;
    [[nodiscard]] StepResult act(PassContext&, const GoalSet&, PlanFrame&) override;
    void explain(PassContext&, const PlanFrame&) const override;

private:
    PlannerRegistry planners_;
};
}  // namespace pat::sim::ai::runtime
