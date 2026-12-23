#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/feud.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::sim {
class World;
namespace economy {
class Breakdown;
}

struct RelationTraitPair {
    // Stable trait slots. The smaller slot is first; pressure stays associated with its direction.
    std::uint16_t a;
    std::uint16_t b;
    core::Fixed32 ab;
    core::Fixed32 ba;
    core::Fixed32 cap;

    [[nodiscard]] bool operator==(const RelationTraitPair&) const = default;
};

struct MediationTraitBonus {
    std::uint16_t slot;
    std::int32_t points;

    [[nodiscard]] bool operator==(const MediationTraitBonus&) const = default;
};

struct RelationUnityRules {
    core::Fixed32 cooling = core::Fixed32::from_ratio(1, 2);
    core::Fixed32 rivalry = core::Fixed32::from_ratio(3, 2);
    core::Fixed32 feud = core::Fixed32::from_int(3);
    core::Fixed32 feud_mutual = core::Fixed32::from_int(4);
    core::Fixed32 cap = core::Fixed32::from_int(6);

    [[nodiscard]] bool operator==(const RelationUnityRules&) const = default;
};

struct RelationCouncilRules {
    std::int32_t rival_penalty = 5;
    std::int32_t rival_cap = 15;
    std::int32_t enemy_penalty = 10;
    std::int32_t enemy_cap = 30;

    [[nodiscard]] bool operator==(const RelationCouncilRules&) const = default;
};

/// The balance shared by command checks, council ranking and office forecasts in the same session.
struct CooperationRules {
    std::int32_t rivalry_permille = 750;
    RelationCouncilRules council;

    [[nodiscard]] bool operator==(const CooperationRules&) const = default;
};

enum class CooperationKind : std::uint8_t { Marriage, Office, Council, Regency, Order };

struct Cooperation {
    std::int32_t factor_permille = 1000;
    FeudDenial denial = FeudDenial::None;
    FeudLevel level = FeudLevel::None;
};

/// One consequence per unordered pair. A council voter penalises a rival but cannot veto an heir.
[[nodiscard]] Cooperation cooperation(const CooperationRules& rules,
                                      const FeudRow& row,
                                      Date today,
                                      CooperationKind kind,
                                      economy::Breakdown* explain = nullptr) noexcept;

[[nodiscard]] Cooperation cooperation(const World& world,
                                      const CooperationRules& rules,
                                      CharacterId a,
                                      CharacterId b,
                                      CooperationKind kind,
                                      economy::Breakdown* explain = nullptr) noexcept;

[[nodiscard]] Cooperation cooperation(const World& world,
                                      CharacterId a,
                                      CharacterId b,
                                      CooperationKind kind,
                                      economy::Breakdown* explain = nullptr) noexcept;

/// Marriage and service use the acting head of the member's own dynasty (including a caretaker).
[[nodiscard]] Cooperation cooperation_with_head(const World& world, CharacterId member, CooperationKind kind);

struct RelationMediationRules {
    std::int32_t base = 10;
    std::int32_t mediate_min = 3;
    std::int32_t mediate_max = 20;
    std::int32_t fresh_days = 90;
    std::int32_t fresh_penalty = 8;
    std::int32_t depth_penalty = 4;
    std::int32_t cooldown_days = 180;
    std::int32_t reconcile_cooldown_days = 365;
    std::int64_t cost_kop = 3000;
    std::int64_t reconcile_cost_kop = 8000;
    std::int32_t reconcile_floor = -10;
    std::int32_t head_party_power_permille = 500;
    std::int32_t head_party_cost_permille = 1500;
    std::vector<MediationTraitBonus> trait_bonuses;

    [[nodiscard]] bool operator==(const RelationMediationRules&) const = default;
};

struct RelationGiftRules {
    std::int64_t min_kop = 1000;
    std::int32_t points_per_1000_kop = 2;
    std::int32_t max_per_gift = 10;
    std::int32_t reason_cap = 30;

    [[nodiscard]] bool operator==(const RelationGiftRules&) const = default;
};

/// Weights and contribution caps are unsigned magnitudes, except for the signed trait table.
struct RelationCauseRules {
    std::int32_t heir_passed_over = 12;
    std::int32_t heir_passed_over_cap = 30;
    std::int32_t heir_rivalry_close = 3;
    std::int32_t heir_rivalry_close_cap = 30;
    std::int32_t heir_rivalry_dispute = 4;
    std::int32_t heir_rivalry_dispute_cap = 40;
    std::int32_t office_passed_over = 8;
    std::int32_t office_passed_over_head = 4;
    std::int32_t office_passed_over_cap = 24;
    std::int32_t favouritism_head = 5;
    std::int32_t favouritism_member = 2;
    std::int32_t favouritism_head_cap = 20;
    std::int32_t favouritism_member_cap = 8;
    std::int32_t favouritism_max_members = 4;
    std::int64_t favouritism_full_gift_kop = 10'000;
    std::int32_t favouritism_small_gift_permille = 500;
    std::int32_t unwanted_match_per_sign = 4;
    std::int32_t unwanted_match_cap = 16;
    std::int32_t defied_head = 25;
    std::int32_t defied_head_cap = 40;
    std::int32_t shamed_house_head = 8;
    std::int32_t shamed_house_member = 3;
    std::int32_t shamed_house_cap = 24;
    std::int32_t shamed_house_max_members = 4;
    std::int32_t compensated_head = 10;
    std::int32_t compensated_enemy = 5;
    std::int32_t compensated_cap = 15;
    std::int32_t event_grievance_cap = 40;
    std::int32_t event_amends_cap = 40;

    [[nodiscard]] bool operator==(const RelationCauseRules&) const = default;
};

/// Balance data for house relations (house-relations-model.md sections 4, 6, 7 and 13).
struct RelationsRules : CooperationRules {
    // Indexed by directed feud level minus one.
    std::array<core::Fixed32, kFeudLevelCount - 1> enter{
        core::Fixed32::from_int(-20), core::Fixed32::from_int(-40), core::Fixed32::from_int(-65)};
    core::Fixed32 hysteresis = core::Fixed32::from_int(8);
    RelationUnityRules unity_per_month;
    RelationMediationRules mediation;
    std::int32_t truce_months = 24;
    std::int32_t reconcile_unity = 2;
    RelationGiftRules gift;
    RelationCauseRules causes;
    bool kindred_enabled = true;
    std::vector<RelationTraitPair> trait_pairs;

    [[nodiscard]] static RelationsRules defaults();
    [[nodiscard]] bool operator==(const RelationsRules&) const = default;
};

/// Negative opinions can meet a higher entry threshold or retain a current level by hysteresis.
[[nodiscard]] FeudLevel
feud_level_for(core::Fixed32 opinion, FeudLevel current, const RelationsRules& rules) noexcept;

/// Number of unordered pairs at Rivalry or Feud in a house (event value 1252).
[[nodiscard]] std::int32_t house_conflict_count(const World& world, DynastyId house);
/// Same count for every house in one pass, indexed by dynasty ID (event 28).
void house_conflict_counts(const World& world, std::vector<std::int32_t>& counts);

/// Whether one of the stable ambitious/proud trait slots is present (monthly heir rivalry).
[[nodiscard]] bool has_heir_rivalry_trait(std::span<const std::uint16_t> traits) noexcept;

struct MediationInput {
    core::Fixed32 diplomacy;
    core::Fixed32 opinion_a_to_head;
    core::Fixed32 opinion_b_to_head;
    std::span<const std::uint16_t> head_traits = {};
    FeudLevel level = FeudLevel::None;
    Date today = kNoDate;
    Date since = kNoDate;
    bool head_is_party = false;
};

/// Power and softening use the same fixed-point arithmetic for application and preview.
[[nodiscard]] core::Fixed32 mediation_power(const RelationsRules& rules,
                                            const MediationInput& input,
                                            economy::Breakdown* explain = nullptr) noexcept;

[[nodiscard]] core::Fixed32 mediation_delta(const RelationsRules& rules, core::Fixed32 power) noexcept;

struct RelationUnityPairs {
    std::uint32_t cooling = 0;
    std::uint32_t rivalry = 0;
    std::uint32_t feud = 0;  ///< Pairs where only one direction is Feud.
    std::uint32_t mutual_feud = 0;
};

/// Classify one stored pair for monthly unity, including truce and mutual hostility.
void count_relation_unity_pair(RelationUnityPairs& pairs, const FeudRow& row, Date today) noexcept;

/// Monthly effect of the pairs alone. When requested, the explanation also includes ordinary unity drift.
[[nodiscard]] core::Fixed32 relation_unity_pressure(const RelationsRules& rules,
                                                    const RelationUnityPairs& pairs,
                                                    core::Fixed32 current_unity,
                                                    economy::Breakdown* explain = nullptr) noexcept;

namespace relations_term {
inline constexpr std::uint16_t kMediationPower = 15000;
inline constexpr std::uint16_t kMediationBase = 15001;
inline constexpr std::uint16_t kMediationDiplomacy = 15002;
inline constexpr std::uint16_t kMediationRespect = 15003;
inline constexpr std::uint16_t kMediationTraits = 15004;
inline constexpr std::uint16_t kMediationFreshness = 15005;
inline constexpr std::uint16_t kMediationDepth = 15006;
inline constexpr std::uint16_t kUnity = 15100;
inline constexpr std::uint16_t kUnityDrift = 15101;
inline constexpr std::uint16_t kUnityTension = 15102;
inline constexpr std::uint16_t kUnityFeud = 15103;
inline constexpr std::uint16_t kUnityCap = 15104;
inline constexpr std::uint16_t kCooperation = 15200;
inline constexpr std::uint16_t kCooperationBase = 15201;
inline constexpr std::uint16_t kCooperationRivalry = 15202;
inline constexpr std::uint16_t kCooperationFeud = 15203;
inline constexpr std::uint16_t kCooperationTruce = 15204;
}  // namespace relations_term

}  // namespace pat::sim
