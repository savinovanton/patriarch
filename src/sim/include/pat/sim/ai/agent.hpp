#pragma once

#include "pat/sim/ai/army_view.hpp"
#include "pat/sim/ai/economy_view.hpp"
#include "pat/sim/ai/faith_view.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/work_budget.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <span>

namespace pat::sim::ai::runtime {
class CommandSink;
struct Knowledge {
    std::vector<HouseView> houses;
    std::vector<PersonView> people;
    GoalFacts facts{};
};
using GoalSet = std::vector<Goal>;
using PlanFrame = Frame;
enum class StepResult { Done, NeedMoreBudget, Nothing };

class DecisionLogWriter {
public:
    DecisionLogWriter() = default;
    DecisionLogWriter(WorkBudget& budget, const BudgetRules& costs)
        : DecisionLogWriter(budget, costs, budget.used()) {}
    DecisionLogWriter(WorkBudget& budget, const BudgetRules& costs, std::uint64_t pass_start)
        : budget_(&budget), fee_(static_cast<std::uint32_t>(costs.log_wu)), accounted_(pass_start) {}
    [[nodiscard]] bool full() const noexcept { return entries_.size() == 8; }
    /// Reserve the whole operation before validation so an issued command always has a receipt.
    [[nodiscard]] bool begin_emit(std::uint32_t cost, bool has_detail = false) {
        const auto count = has_detail ? 2U : 1U;
        return entries_.size() + count <= 8 &&
               (!budget_ || (budget_->remaining() >= count * fee_ + cost && budget_->try_spend(cost)));
    }
    [[nodiscard]] bool append(LogEntry entry) {
        if (full() || (budget_ && !budget_->try_spend(fee_))) {
            return false;
        }
        // A receipt owns the work paid since the previous one, including its own writing fee.
        // The first one also includes the pass overhead. Never include a previous house's work.
        if (budget_) {
            entry.wu = static_cast<std::uint16_t>(std::min<std::uint64_t>(
                budget_->used() - accounted_, std::numeric_limits<std::uint16_t>::max()));
            accounted_ = budget_->used();
        }
        entries_.push_back(entry);
        return true;
    }
    /// Attach the score to the receipt reserved by begin_emit, without charging for a second entry.
    void explain_issued(std::int32_t score, std::array<TopTerm, 3> terms) {
        if (!entries_.empty() && entries_.back().outcome == Outcome::Issued) {
            entries_.back().utility = score;
            entries_.back().top = terms;
        }
    }
    [[nodiscard]] std::span<const LogEntry> entries() const { return entries_; }

private:
    WorkBudget* budget_ = nullptr;
    std::uint32_t fee_ = 0;
    std::uint64_t accounted_ = 0;
    std::vector<LogEntry> entries_;
};
struct Commitment {
    std::uint8_t goal = 0;
    std::uint64_t object = 0;
    Date since = kNoDate;
    std::int32_t utility = 0;
};

struct Plan {
    CommandPayload payload;
    bool starts_commitment = false;
    std::optional<Candidate> assessment{};
    /// Optional domain receipt linked to the ordinary command by the same goal and day.
    std::optional<LogEntry> detail{};
    /// A calendar limit applies only when this order is actually queued.
    std::optional<Cooldown> cooldown{};
    /// Paying principal or funding an asset uses cash but is not a sunk utility cost.
    std::optional<economy::Kopecks> payment{};
    economy::Kopecks reserve = 0;
};

struct PassContext {
    const AiView& view;
    const AiRules& rules;
    WorkBudget& wu;
    CommandSink& out;
    DecisionLogWriter& log;
    std::uint64_t pass_seed = 0;
    std::uint8_t tier = 1;
    Commitment commitment{};
    std::array<Utility, kLastGoalKind> ratings{};
    std::vector<LogEntry> explanations{};
    std::vector<Cooldown> cooldowns{};
    std::uint16_t goal_ap = 0;
    /// Scratch shortlist for the current snapshot only. Suspended work stores keys in the frame.
    std::array<std::optional<Candidate>, kLastPlannerId> shortlist{};
    /// Priced actions live for this immutable tick only. Persist a decision by key, never by payload.
    std::vector<Plan> quotes{};
    /// One immutable snapshot shared by both goals. A new tick always obtains fresh prices.
    std::optional<std::vector<EstateChoice>> estates{};
    std::optional<std::vector<ArmyChoice>> army_orders{};
    std::optional<std::vector<FaithChoice>> faith_orders{};
    std::array<LogEntry, 2> faith_notes{};
    [[nodiscard]] Plan* quoted(std::uint64_t object, CommandType tag);
    [[nodiscard]] DecisionRules decision_rules() const;
    [[nodiscard]] bool cooling_down(GoalKind goal, std::uint64_t object) const;
    [[nodiscard]] std::size_t candidate_limit(std::size_t full) const noexcept {
        return tier == 2 ? full / 2 : full;
    }
    [[nodiscard]] bool allows(GoalKind kind) const noexcept {
        return tier != 3 || kind == GoalKind::SecureLine || kind == GoalKind::ProtectSelf;
    }
};

/// Separate namespace from the persistent ai::Agent row (E17-T02).
class Agent {
public:
    virtual ~Agent() = default;
    [[nodiscard]] virtual AgentKind kind() const = 0;
    virtual void perceive(PassContext&, Knowledge&) = 0;
    /// Costed discovery precedes ranking. Done starts a new selection, Nothing retains a saved
    /// action's goal order. A deferred survey must fill in the frame before returning.
    [[nodiscard]] virtual StepResult survey(PassContext&, Knowledge&, PlanFrame&) {
        return StepResult::Nothing;
    }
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
