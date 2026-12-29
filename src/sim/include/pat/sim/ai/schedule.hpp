#pragma once

#include "pat/sim/ai/agent.hpp"

namespace pat::sim {
class Simulation;
namespace ai {
/// Inputs to the initial ranking. Recent ties and deaths come from the scenario's known history.
struct Significance {
    bool claimant_or_candidate = false;
    bool plotter_in_crisis = false;
    bool player_link = false;
    std::int32_t honor_rank = 0;
    bool head_died = false;
};
[[nodiscard]] std::int32_t significance(const ScheduleRules& rules, Significance facts) noexcept;
/// Rank is one-based. A nonzero scenario override takes precedence over significance.
[[nodiscard]] std::uint8_t initial_tier(const ScheduleRules& rules,
                                        std::int32_t score,
                                        std::int32_t rank,
                                        std::uint8_t force_tier = 0) noexcept;
/// The same boundaries and reason codes apply to scheduled and developer-requested changes.
[[nodiscard]] cmd::SetAgentTier
promote_agent(const ScheduleRules& rules, const Agent& agent, std::uint8_t tier, Date today) noexcept;
[[nodiscard]] cmd::SetAgentTier restore_tier(const Agent& agent) noexcept;

/// Optional observation of the last AI day. Never saved, hashed, or read to make decisions.
/// Peaks span days since installation/state restore; all other fields are replaced each day.
struct ScheduleCounters {
    Date date = kNoDate;
    std::uint64_t wu_available = 0;
    std::uint64_t wu_used = 0;
    std::uint64_t peak_wu_used = 0;
    std::uint32_t carry_in = 0;
    std::uint32_t carry_out = 0;
    std::uint32_t scheduled = 0;
    std::uint32_t passes = 0;
    std::uint32_t completed = 0;
    std::uint32_t partial = 0;
    /// Runnable entries not completed because of the WU budget, including an interrupted pass.
    std::uint32_t deferrals = 0;
    /// Age at the start of the day, before today's passes; a due-today entry has age zero.
    std::int32_t oldest_overdue_days = 0;
    std::int32_t peak_overdue_days = 0;
};
/// Install after the domain systems. Counters are optional, owned by the caller and simulation-thread only.
void install_ai_systems(Simulation& simulation,
                        std::shared_ptr<const AiRules> rules,
                        runtime::AgentRegistry registry,
                        std::shared_ptr<ScheduleCounters> counters = {});
}  // namespace ai
}  // namespace pat::sim
