#pragma once

#include "pat/sim/ai/tables.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <optional>
#include <span>

namespace pat::sim::ai {
namespace term {
inline constexpr std::uint16_t kUtility = 19000;
inline constexpr std::uint16_t kBase = 19001;
inline constexpr std::uint16_t kArchetype = 19002;
inline constexpr std::uint16_t kDifficulty = 19003;
inline constexpr std::uint16_t kBias = 19004;
inline constexpr std::uint16_t kAttention = 19005;
inline constexpr std::uint16_t kLoss = 19006;
inline constexpr std::uint16_t kHold = 19007;
inline constexpr std::uint16_t kNoise = 19008;
inline constexpr std::uint16_t kCandidate = 19100;
inline constexpr std::uint16_t kDomain = 19101;
inline constexpr std::uint16_t kGoal = 19102;
inline constexpr std::uint16_t kRisk = 19103;
inline constexpr std::uint16_t kPlayer = 19104;
inline constexpr std::uint16_t kCandidateAp = 19105;
inline constexpr std::uint16_t kCandidateLoss = 19106;
inline constexpr std::uint16_t kCandidateNoise = 19107;
inline constexpr std::uint16_t kPetitionGap = 19108;
inline constexpr std::uint16_t kPetitionGift = 19109;
inline constexpr std::uint16_t kPetitionInfluence = 19110;
inline constexpr std::uint16_t kBuildCost = 19111;
inline constexpr std::uint16_t kBuildIncome = 19112;
inline constexpr std::uint16_t kBuildMonths = 19113;
inline constexpr std::uint16_t kEventWeight = 19500;
inline constexpr std::uint16_t kEventChance = 19501;
inline constexpr std::uint16_t kEventMultiplier = 19502;
}  // namespace term

[[nodiscard]] constexpr std::size_t goal_index(GoalKind goal) noexcept {
    return static_cast<std::size_t>(goal) - 1;
}

struct ActionCost {
    std::uint16_t ap = 0;
    economy::Kopecks loss = 0;  ///< nonrecoverable cost only, never the principal of an investment
    bool operator==(const ActionCost&) const = default;
};

[[nodiscard]] economy::Kopecks monthly_outflow(std::span<const economy::Kopecks> lines) noexcept;

/// Own facts and public opportunities. The domain planners supply scores from their existing rules.
struct GoalFacts {
    std::int32_t offices = 0;
    std::int32_t best_office = 0;
    std::optional<int> heir_age;
    std::int32_t free_adults = 0;
    std::int32_t best_match = 0;
    bool family_order = false;  ///< A vacant appointment or schooling can be acted on directly.
    economy::Kopecks treasury = 0;
    economy::Kopecks monthly_cost = 0;
    std::int32_t payback_months = 0;
    bool investment = false;
    std::int32_t policy_pressure_pm = 0;
    std::int32_t favor_x100 = 0;
    bool gift = false;
    bool service = false;
    std::int32_t suspicion_x100 = 0;
    std::int32_t disgraced = 0;
    bool denounced = false;
    bool protection = false;
    std::int32_t faith_protection_need = 0;
    crisis::Stance stance = crisis::Stance::Loyalist;
    bool own_claim = false;
    std::uint8_t phase = 0;
    std::int32_t best_claim = 0;
    std::int32_t max_unrest_raw = 0;
    bool rebels = false;
    bool militia = false;
    std::int32_t attack_pm = 0;
    bool tax_relief = false;
    std::array<ActionCost, kLastGoalKind> costs{};
};
struct Factors {
    std::int32_t need = 0;
    std::int32_t opportunity = 0;
    std::int32_t minimum_base = 0;  ///< Applied after need and opportunity, before weights and costs.
    bool operator==(const Factors&) const = default;
};
struct DecisionRules {
    const AiRules& rules;
    Archetype archetype;
    Difficulty difficulty;
    std::uint64_t pass_seed = 0;
};
struct Utility {
    std::int32_t net = 0;                        ///< commitment floor and admission use utility before noise
    std::int32_t rank = 0;                       ///< after keyed noise and hysteresis
    std::optional<std::int32_t> ordinary_net{};  ///< Without the minimum, when it raised the base.
    bool operator==(const Utility&) const = default;
};
struct Candidate {
    std::uint64_t object = 0;
    std::uint16_t tag = 0;
    std::int32_t domain_pm = 0;
    bool risk = false;
    bool targets_player = false;
    ActionCost cost;
    std::optional<std::int32_t> goal_net{};  ///< Transient quote override; never stored in an AI frame.
};

[[nodiscard]] std::int32_t office_opportunity(const GoalsRules& rules, std::int32_t value) noexcept;
[[nodiscard]] std::int32_t payback_opportunity(const GoalsRules& rules, std::int32_t months) noexcept;
[[nodiscard]] std::int32_t match_opportunity(const GoalsRules& rules, std::int32_t value) noexcept;
[[nodiscard]] Factors factors(GoalKind goal, const GoalsRules& rules, const GoalFacts& facts) noexcept;
[[nodiscard]] std::int32_t keyed_noise(const DecisionRules& input, std::uint64_t key) noexcept;
[[nodiscard]] Utility goal_utility(const DecisionRules& input,
                                   GoalKind goal,
                                   Factors values,
                                   ActionCost cost,
                                   std::int32_t bias_pm,
                                   bool held,
                                   economy::Breakdown* out = nullptr) noexcept;
[[nodiscard]] std::int32_t candidate_score(const DecisionRules& input,
                                           std::int32_t net,
                                           const Candidate& candidate,
                                           economy::Breakdown* out = nullptr) noexcept;
/// Highest positive score, then smallest object key and tag.
[[nodiscard]] bool better_candidate(std::int32_t score,
                                    std::uint64_t object,
                                    std::uint16_t tag,
                                    const Frame& incumbent) noexcept;
}  // namespace pat::sim::ai
