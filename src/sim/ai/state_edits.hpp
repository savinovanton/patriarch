#pragma once

#include "pat/sim/ai/tables.hpp"
#include "pat/sim/world.hpp"

#include "../sorted_rows.hpp"

namespace pat::sim::ai::detail {
/// A goal of M1 as the raw number the tables store.
inline bool goal_number_ok(std::uint8_t goal) {
    return goal >= 1 && goal <= kLastGoalKind;
}

inline bool utility_ok(std::int32_t value) {
    return value >= -kMaxUtility && value <= kMaxUtility;
}

inline bool commitment_values_ok(const Agent& agent, Date today) {
    return goal_number_ok(agent.commit_goal) && is_sane_date(agent.commit_since) &&
           agent.commit_since <= today && utility_ok(agent.commit_utility);
}

inline bool cooldown_values_ok(const Cooldown& cooldown, Date today) {
    return is_sane_date(cooldown.until) && cooldown.until >= today - 1;
}

inline void clear_commitment(Agent& agent) {
    agent.commit_goal = 0;
    agent.commit_object = 0;
    agent.commit_since = kNoDate;
    agent.commit_utility = 0;
}

inline void clear_candidate(Frame& frame) {
    frame.best_key = 0;
    frame.best_score = 0;
    frame.best_tag = 0;
}

inline bool store_cooldown(State& state, const Cooldown& row) {
    using namespace pat::sim::detail;
    if (!find_row(state.cooldowns, row.key(), &Cooldown::key)) {
        const auto range = rows_of(state.cooldowns, row.dynasty);
        if (range.size() >= static_cast<std::ptrdiff_t>(kMaxCooldownsPerAgent)) {
            const auto victim = std::ranges::min_element(range, {}, &Cooldown::until);
            if (row.until < victim->until) {
                return false;
            }
            state.cooldowns.erase(state.cooldowns.begin() + (victim - state.cooldowns.begin()));
        }
    }
    replace_row(state.cooldowns, row, &Cooldown::key);
    return true;
}
inline std::optional<std::uint32_t> append_log(State& state, LogEntry row) {
    using namespace pat::sim::detail;
    if (state.meta.next_log_seq == kMaxCounter) {
        return std::nullopt;
    }
    row.seq = state.meta.next_log_seq++;
    if (rows_of(state.log, row.dynasty).size() >= static_cast<std::ptrdiff_t>(kLogRing)) {
        state.log.erase(rows_of(state.log, row.dynasty).begin());
    }
    state.log.insert(rows_of(state.log, row.dynasty).end(), row);
    return row.seq;
}
}  // namespace pat::sim::ai::detail
