#pragma once

#include "pat/sim/ai/tables.hpp"

namespace pat::sim {
class World;
enum class CommandType : std::uint16_t;

namespace ai {
/// Every pass pays for perception and ranking before entering any of its planners.
[[nodiscard]] inline std::uint64_t pass_overhead(const BudgetRules& budget) noexcept {
    return static_cast<std::uint64_t>(budget.pass_wu) +
           static_cast<std::uint64_t>(budget.goal_wu) * kLastGoalKind;
}
/// A day's unused work cannot compound into an unbounded burst (section 6.2).
[[nodiscard]] inline std::uint32_t carry_limit(const BudgetRules& budget) noexcept {
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(budget.quota_wu) * budget.carry_pm / 1000);
}
[[nodiscard]] inline std::int64_t attention_cap(const AiRules& rules, Difficulty difficulty) noexcept {
    return static_cast<std::int64_t>(rules.attention.cap_mult) * rules.attention.max_refill *
           rules.difficulty[static_cast<std::size_t>(difficulty) - 1].ap_mult_pm / 1000;
}

struct Attention {
    Date month;
    std::uint16_t stock = 0;
    std::uint16_t allowance = 0;
};
/// Reconstruct the original spending limit on a continuation. Earlier issues were already paid.
[[nodiscard]] Attention
pass_attention(const World& world, const Agent& row, const AiRules& rules, std::uint16_t already_spent = 0);
[[nodiscard]] std::uint16_t attention_cost(const CommandCostsRules& costs, CommandType type) noexcept;
}  // namespace ai
}  // namespace pat::sim
