#pragma once

#include "pat/sim/ai/dynasty_agent.hpp"

namespace pat::sim::ai::runtime {
/// Uses only the house's public snapshot. E8 still owns negotiation answers and wedding dates.
class DynastyPlanner final : public Planner {
public:
    [[nodiscard]] PlannerId id() const override { return PlannerId::Dynasty; }
    [[nodiscard]] std::span<const GoalKind> goals() const override;
    StepResult survey(PassContext& context, GoalFacts& facts, PlanFrame& frame) override;
    StepResult step(PassContext& context, GoalKind goal, PlanFrame& frame) override;
    [[nodiscard]] std::optional<Plan>
    materialize(const AiView& view, GoalKind goal, std::uint64_t object, CommandType tag) const override;
};
}  // namespace pat::sim::ai::runtime
