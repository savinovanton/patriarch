#pragma once

#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/game/goal_rules.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/succession_rules.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::sim {
class World;
}

namespace pat::sim::game {

inline constexpr int kFirstScoreYear = 1703;
inline constexpr int kLastScoreYear = 1780;
inline constexpr std::size_t kMaxScoredHouses = kMaxScoreRows / (kLastScoreYear - kFirstScoreYear + 1);

/// Command weights for the key decision log (0 disables recording).
struct KeyCommandRules {
    std::uint8_t change_goal = 5;
    std::uint8_t set_heir = 6;
    std::uint8_t change_succession_law = 7;
    std::uint8_t disown = 6;
    std::uint8_t tonsure = 4;
    std::uint8_t press_claim = 8;
    std::uint8_t start_plot = 8;
    std::uint8_t execute_coup = 10;
    std::uint8_t denounce = 6;
    std::uint8_t set_faith_stance = 7;
    std::uint8_t take_loan = 3;
    std::uint8_t respond_marriage = 5;
    std::uint8_t assign_office = 3;
    std::uint32_t loan_min_rubles = 1000;
    std::uint8_t consequence_months = 12;

    [[nodiscard]] bool operator==(const KeyCommandRules&) const = default;
};

/// Dynasty scoring and key decision rules.
struct GameRules {
    std::int32_t wealth_rubles = 100;
    std::int32_t development = 20;
    std::int32_t honor_divisor = 10;
    std::int32_t prestige_divisor = 5;
    std::int32_t office = 20;
    std::int32_t living = 10;
    std::int32_t heir = 20;
    std::int32_t influence = 1;
    std::int32_t church_center = 50;
    std::int32_t church_divisor = 2;
    std::int32_t change_factor_pm = 900;
    std::int32_t secondary_bonus_pm = 400;
    std::array<std::int32_t, kLastGoal + 1> bonus{0, 500, 500, 500, 1000, 0};
    KeyCommandRules key_commands{};
    GoalRules goals{};
    std::array<bool, kLastGoal + 1> offered_goals{false, true, true, true, true, true};

    [[nodiscard]] bool operator==(const GameRules&) const = default;
};

[[nodiscard]] economy::Breakdown
dynasty_score(const World& world,
              const GameRules& rules,
              DynastyId dynasty,
              const SuccessionRules& succession = SuccessionRules::defaults());

/// Single tie break for the live ranking and saved annual snapshots.
[[nodiscard]] constexpr bool score_precedes(const ScoreRow& a, const ScoreRow& b) noexcept {
    return a.score != b.score ? a.score > b.score : a.dynasty < b.dynasty;
}

/// Highest score first, then the lowest dynasty ID. Only distinct existing houses are ranked.
[[nodiscard]] std::vector<ScoreRow>
dynasty_ranking(const World& world,
                const GameRules& rules,
                std::span<const DynastyId> dynasties,
                std::int16_t year,
                const SuccessionRules& succession = SuccessionRules::defaults());

}  // namespace pat::sim::game
