#pragma once

#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/game/goal_rules.hpp"
#include "pat/sim/game/tables.hpp"

#include <cstdint>

namespace pat::sim {
class World;
}

namespace pat::sim::game {

namespace goal_term {
inline constexpr std::uint16_t kSurvive = 22100;
inline constexpr std::uint16_t kSurviveTime = 22101;
inline constexpr std::uint16_t kPhase = 22102;
inline constexpr std::uint16_t kStability = 22103;
inline constexpr std::uint16_t kLawfulLine = 22104;
inline constexpr std::uint16_t kOffice = 22200;
inline constexpr std::uint16_t kOfficeMonths = 22201;
inline constexpr std::uint16_t kOfficeHolder = 22202;
inline constexpr std::uint16_t kScore = 22300;
inline constexpr std::uint16_t kScoreRank = 22301;
inline constexpr std::uint16_t kScoreStreak = 22302;
inline constexpr std::uint16_t kScoreComparison = 22303;
inline constexpr std::uint16_t kThrone = 22400;
inline constexpr std::uint16_t kThroneMonths = 22401;
inline constexpr std::uint16_t kSandbox = 22490;
/// A resolved row explains its recorded progress under its root code plus this offset.
inline constexpr std::uint16_t kRecordedOffset = 9;
}  // namespace goal_term

struct GoalProgress {
    GoalRow row;
    economy::Breakdown breakdown;
};

/// Proposes the row as of today and explains its progress in ppm, without changing World.
/// A resolved row retains its recorded values. An active row's counters come from the current
/// tenure or persisted annual snapshots so evaluating the same state is idempotent.
[[nodiscard]] GoalProgress evaluate_goal(const World& world, const GoalRules& rules, const GoalRow& row);

}  // namespace pat::sim::game
