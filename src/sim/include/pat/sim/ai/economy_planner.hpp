#pragma once

#include "pat/sim/ai/dynasty_agent.hpp"

namespace pat::sim::ai::runtime {
class EconomyPlanner final : public Planner {
public:
    /// Tests may discard the transient quotes to compare the direct evaluation with the cached one.
    explicit EconomyPlanner(bool cache = true) : cache_(cache) {}
    [[nodiscard]] PlannerId id() const override { return PlannerId::Economy; }
    [[nodiscard]] std::span<const GoalKind> goals() const override;
    StepResult survey(PassContext&, GoalFacts&, PlanFrame&) override;
    StepResult step(PassContext&, GoalKind, PlanFrame&) override;
    [[nodiscard]] std::optional<Plan>
    materialize(const AiView&, GoalKind, std::uint64_t object, CommandType tag) const override;

private:
    bool cache_;
};
}  // namespace pat::sim::ai::runtime
