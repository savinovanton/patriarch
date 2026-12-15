#pragma once

#include "pat/sim/ai/view.hpp"
#include "pat/sim/work_budget.hpp"

#include <array>
#include <memory>
#include <span>

namespace pat::sim::ai::runtime {
class CommandSink;
struct Knowledge {
    std::vector<HouseView> houses;
    std::vector<PersonView> people;
};
using GoalSet = std::vector<Goal>;
using PlanFrame = Frame;
enum class StepResult { Done, NeedMoreBudget, Nothing };

class DecisionLogWriter {
public:
    [[nodiscard]] bool append(LogEntry entry) {
        if (entries_.size() == 8) {
            return false;
        }
        entries_.push_back(entry);
        return true;
    }
    [[nodiscard]] std::span<const LogEntry> entries() const { return entries_; }

private:
    std::vector<LogEntry> entries_;
};
struct PassContext {
    const AiView& view;
    const AiRules& rules;
    WorkBudget& wu;
    CommandSink& out;
    DecisionLogWriter& log;
    std::uint64_t pass_seed = 0;
};

/// Separate namespace from the persistent ai::Agent row (E17-T02).
class Agent {
public:
    virtual ~Agent() = default;
    [[nodiscard]] virtual AgentKind kind() const = 0;
    virtual void perceive(PassContext&, Knowledge&) = 0;
    virtual void deliberate(PassContext&, const Knowledge&, GoalSet&) = 0;
    [[nodiscard]] virtual StepResult act(PassContext&, const GoalSet&, PlanFrame&) = 0;
    virtual void explain(PassContext&, const PlanFrame&) const = 0;
};
class AgentRegistry {
public:
    /// M1 implements only Dynasty. Duplicate registrations cannot silently replace an agent.
    [[nodiscard]] bool add(std::unique_ptr<Agent> agent);
    [[nodiscard]] Agent* find(AgentKind kind) const;

private:
    std::array<std::unique_ptr<Agent>, kLastAgentKind + 1> agents_;
};
}  // namespace pat::sim::ai::runtime
