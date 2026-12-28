#pragma once

#include "pat/sim/ai/dynasty_agent.hpp"

namespace pat::sim::ai::runtime {
class PoliticalPlanner final : public Planner {
public:
    [[nodiscard]] PlannerId id() const override { return PlannerId::Political; }
    [[nodiscard]] std::span<const GoalKind> goals() const override;
    void opportunities(const AiView&, const AiRules&, GoalFacts&) const override;
    StepResult step(PassContext&, GoalKind, PlanFrame&) override;
    [[nodiscard]] std::optional<Plan>
    materialize(const AiView&, GoalKind, std::uint64_t object, CommandType tag) const override;
};
}  // namespace pat::sim::ai::runtime
