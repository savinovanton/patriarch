#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/court/tables.hpp"
#include "pat/sim/influence.hpp"
#include "pat/sim/marriage_rules.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pat::sim {

class World;
struct CommandContent;
namespace economy {
class Breakdown;
}

// Scalar rules shared by the declaration, validation, canonical hash and content reader.
// PD fields tagged Hundredths are written as decimal points. The rest are integers.
#define PAT_INFLUENCE_SCALARS(X)                                                                             \
    X(root, start_x100, start_x100, Integer, 3000, 0, kMaxInfluenceX100)                                     \
    X(income, house, house_x100, Hundredths, 100, 0, kMaxInfluenceX100)                                      \
    X(income, favor_permille, favor_permille, Integer, 20, 0, 1000)                                          \
    X(income, unity_per_point, unity_x100_per_point, Hundredths, 1, 0, kMaxInfluenceX100)                    \
    X(income, disgrace, disgrace_x100, Hundredths, 50, 0, kMaxInfluenceX100)                                 \
    X(income, disgrace_cap, disgrace_cap_x100, Hundredths, 200, 0, kMaxInfluenceX100)                        \
    X(income, arrears, arrears_x100, Hundredths, 100, 0, kMaxInfluenceX100)                                  \
    X(income, monthly_min, monthly_min_x100, Hundredths, -200, -kMaxInfluenceX100, 0)                        \
    X(income, monthly_max, monthly_max_x100, Hundredths, 800, 0, kMaxInfluenceX100)                          \
    X(income, office_cap, office_cap_x100, Hundredths, 500, 0, kMaxInfluenceX100)                            \
    X(cap, base, cap_base_x100, Hundredths, 6000, 0, kMaxInfluenceX100)                                      \
    X(cap, per_rank, cap_per_rank_x100, Hundredths, 500, 0, kMaxInfluenceX100)                               \
    X(cap, per_office, cap_per_office_x100, Hundredths, 300, 0, kMaxInfluenceX100)                           \
    X(cap, max, cap_max_x100, Hundredths, 15000, 0, kMaxInfluenceX100)                                       \
    X(cap, over_cap_decay_permille, over_cap_decay_permille, Integer, 150, 0, 1000)                          \
    X(mediation, soften_per_level, soften_per_level_x100, Hundredths, 300, 0, kMaxInfluenceX100)             \
    X(mediation, reconcile_per_level, reconcile_per_level_x100, Hundredths, 600, 0, kMaxInfluenceX100)       \
    X(mediation, head_party_permille, head_party_permille, Integer, 1500, 1000, 10000)                       \
    X(gift, min, gift_min_x100, Hundredths, 100, 1, kMaxInfluenceX100)                                       \
    X(gift, points_per_point, gift_points_per_point, Integer, 2, 1, 100)                                     \
    X(gift, max_per_gift, gift_max_per_gift, Integer, 10, 0, 100)                                            \
    X(petition, points_per_utility, petition_x100_per_utility, Hundredths, 200, 1, kMaxInfluenceX100)        \
    X(petition, max_utility, petition_max_utility, Integer, 15, 0, court::kMaxPetitionPush)                  \
    X(ai, reserve, ai_reserve_x100, Hundredths, 1000, 0, kMaxInfluenceX100)

/// Influence balance data. Weights for offices are indexed by stable court slot; zero is unused.
struct InfluenceRules {
#define PAT_INFLUENCE_DECL(group, key, name, type, def, lo, hi) std::int32_t name = def;
    PAT_INFLUENCE_SCALARS(PAT_INFLUENCE_DECL)
#undef PAT_INFLUENCE_DECL
    std::array<std::int32_t, kMarriageRankCount> rank_x100{};
    std::array<std::int32_t, court::kMaxOfficeTypeSlot + 1> office_x100{};

    [[nodiscard]] static InfluenceRules defaults() noexcept;
    [[nodiscard]] std::uint64_t hash() const noexcept;
    [[nodiscard]] bool operator==(const InfluenceRules&) const = default;
};

[[nodiscard]] const InfluenceRules& influence_rules(const CommandContent& content);

/// Common price of petition backing in simulation and review UI.
[[nodiscard]] constexpr std::int32_t petition_limit_x100(const InfluenceRules& rules) noexcept {
    return rules.petition_max_utility * rules.petition_x100_per_utility;
}

struct InfluenceRulesError {
    std::string message;
    std::string field;
};

[[nodiscard]] core::Result<void, InfluenceRulesError> validate(const InfluenceRules& rules);

struct InfluenceIncome {
    std::int32_t income_x100 = 0;  ///< Monthly income, after the income clamp.
    std::int32_t gain_x100 = 0;    ///< Positive income admitted below the cap.
    std::int32_t lost_x100 = 0;    ///< Positive income discarded because there is no room.
    std::int32_t decay_x100 = 0;   ///< Balance lost to decay; non-negative.
    std::int32_t delta_x100 = 0;   ///< Signed change that can actually be applied.

    [[nodiscard]] bool operator==(const InfluenceIncome&) const = default;
};

/// Pure queries of the current world. Unknown dynasties have zero income, cap and balance.
[[nodiscard]] InfluenceIncome influence_income(const World& world,
                                               const InfluenceRules& rules,
                                               const MarriageRules& marriage_rules,
                                               DynastyId dynasty,
                                               economy::Breakdown* breakdown = nullptr) noexcept;
/// Same calculation for all dynasties, in id order, with a single pass over court offices.
[[nodiscard]] std::vector<InfluenceIncome>
influence_income_all(const World& world, const InfluenceRules& rules, const MarriageRules& marriage_rules);
[[nodiscard]] std::int32_t influence_cap(const World& world,
                                         const InfluenceRules& rules,
                                         const MarriageRules& marriage_rules,
                                         DynastyId dynasty,
                                         economy::Breakdown* breakdown = nullptr) noexcept;
/// Both arguments are in hundredths. The balance comes from the current snapshot.
[[nodiscard]] constexpr std::int32_t influence_shortfall(std::int32_t balance_x100,
                                                         std::int32_t price_x100) noexcept {
    return price_x100 <= balance_x100 ? 0 : price_x100 - balance_x100;
}
[[nodiscard]] std::int32_t
influence_shortfall(const World& world, DynastyId dynasty, std::int32_t price_x100) noexcept;

namespace influence_term {
inline constexpr std::uint16_t kIncome = 15300;
inline constexpr std::uint16_t kHouse = 15301;
inline constexpr std::uint16_t kRank = 15302;
inline constexpr std::uint16_t kOffices = 15303;
inline constexpr std::uint16_t kFavor = 15304;
inline constexpr std::uint16_t kUnity = 15305;
inline constexpr std::uint16_t kDisgrace = 15306;
inline constexpr std::uint16_t kArrears = 15307;
inline constexpr std::uint16_t kClamp = 15308;
inline constexpr std::uint16_t kLostOverCap = 15309;
inline constexpr std::uint16_t kOverCapDecay = 15310;
/// Built-in office slot 1 through 13 uses codes 15311 through 15323.
inline constexpr std::uint16_t kOfficeFirst = 15311;
inline constexpr std::uint16_t kOtherOffices = 15324;
inline constexpr std::uint16_t kOfficeClamp = 15325;
inline constexpr std::uint16_t kBalanceFloor = 15326;
inline constexpr std::uint16_t kCap = 15360;
inline constexpr std::uint16_t kCapBase = 15361;
inline constexpr std::uint16_t kCapRank = 15362;
inline constexpr std::uint16_t kCapOffices = 15363;
}  // namespace influence_term

}  // namespace pat::sim
