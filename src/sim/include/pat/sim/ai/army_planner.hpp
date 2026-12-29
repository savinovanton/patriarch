#pragma once

#include "pat/sim/ai/dynasty_agent.hpp"

namespace pat::sim::ai::runtime {
class ArmyPlanner final : public Planner {
public:
    [[nodiscard]] PlannerId id() const override { return PlannerId::Army; }
    [[nodiscard]] std::span<const GoalKind> goals() const override;
    StepResult survey(PassContext&, GoalFacts&, PlanFrame&) override;
    StepResult step(PassContext&, GoalKind, PlanFrame&) override;
    [[nodiscard]] std::optional<Plan>
    materialize(const AiView&, GoalKind, std::uint64_t object, CommandType tag) const override;
};
}  // namespace pat::sim::ai::runtime
