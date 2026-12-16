#pragma once

#include "pat/sim/ai/tables.hpp"

#include "../sorted_rows.hpp"

namespace pat::sim::ai::detail {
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
