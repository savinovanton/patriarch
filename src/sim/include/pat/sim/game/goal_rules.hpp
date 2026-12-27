#pragma once

#include "pat/sim/court/tables.hpp"
#include "pat/sim/date.hpp"

#include <cstdint>
#include <vector>

namespace pat::sim::game {

/// E30-Q3, E30-Q4 (#364, #776). Policy for the five presets in game_rules "main".
/// Bonuses and the score multiplier remain in GameRules, shared with dynasty_score.
struct GoalRules {
    Date survive_deadline = Date::from_ymd(1723, 1, 1);
    std::uint8_t max_phase = 1;
    std::int32_t min_stability = 55;
    bool lawful_line = true;
    /// Military and chancery seats plus the sovereign's favourite, in ascending data slot order.
    std::vector<court::OfficeTypeId> offices{8, 9, 10, 11, 13};
    std::uint16_t office_months = 12;
    std::uint8_t score_rank = 1;
    std::uint8_t score_snapshots = 2;
    std::int16_t score_not_before = 1713;
    std::uint16_t throne_months = 6;
    std::uint16_t change_lock_months = 60;
    bool failed_free_change = true;
    Date end_date = Date::from_ymd(1780, 1, 1);
    [[nodiscard]] bool operator==(const GoalRules&) const = default;
};

}  // namespace pat::sim::game
