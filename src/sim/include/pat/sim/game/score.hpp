#pragma once

#include "pat/sim/economy/breakdown.hpp"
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

/// Weights for whole dynasty score points (game-start-model section 9).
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

    [[nodiscard]] bool operator==(const GameRules&) const = default;
};

[[nodiscard]] economy::Breakdown
dynasty_score(const World& world,
              const GameRules& rules,
              DynastyId dynasty,
              const SuccessionRules& succession = SuccessionRules::defaults());

/// Highest score first, then the lowest dynasty ID. Only distinct existing houses are ranked.
[[nodiscard]] std::vector<ScoreRow>
dynasty_ranking(const World& world,
                const GameRules& rules,
                std::span<const DynastyId> dynasties,
                std::int16_t year,
                const SuccessionRules& succession = SuccessionRules::defaults());

}  // namespace pat::sim::game
