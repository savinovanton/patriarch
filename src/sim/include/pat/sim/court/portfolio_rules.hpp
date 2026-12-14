#pragma once
#include "pat/sim/court_rules.hpp"

#include <array>
#include <map>
#include <string_view>

namespace pat::sim {
enum class PortfolioDomain : std::uint8_t { Treasury = 1, Education = 2, Province = 4 };
enum class PortfolioTarget : std::uint8_t { None, Dynasty, Province, Character };
enum class PortfolioEffect : std::uint8_t {
    CrownTaxShift,
    QuotaPermille,
    LoanRatePermille,
    LoanLimitPermille,
    DeferQuotaDays,
    LoanKop,
    CorruptionPermille,
    Control,
    TaxShift,
    Unrest,
    Mood,
    FeedingPermille,
    EducationFocus,
    EducationRatePermille,
    NobilityOpinionX100,
    Opinion,
    Education,
    Stress,
};
enum class PortfolioEffectUse : std::uint8_t { Course = 1, Order = 2 };
inline constexpr auto kTreasuryEffects = static_cast<std::uint8_t>(PortfolioDomain::Treasury);
inline constexpr auto kEducationEffects = static_cast<std::uint8_t>(PortfolioDomain::Education);
inline constexpr auto kProvinceEffects = static_cast<std::uint8_t>(PortfolioDomain::Province);
inline constexpr auto kCourseEffects = static_cast<std::uint8_t>(PortfolioEffectUse::Course);
inline constexpr auto kOrderEffects = static_cast<std::uint8_t>(PortfolioEffectUse::Order);
struct PortfolioEffectDef {
    PortfolioEffect effect;
    std::string_view key;
    std::uint8_t domains;
    std::uint8_t uses;  // PortfolioEffectUse mask
    std::int64_t min, max;
};
inline constexpr std::array<PortfolioEffectDef, 18> kPortfolioEffects{{
    {PortfolioEffect::CrownTaxShift, "crown_tax_shift", kTreasuryEffects, kCourseEffects, -1, 1},
    {PortfolioEffect::QuotaPermille, "quota_permille", kTreasuryEffects, kCourseEffects, 0, 2000},
    {PortfolioEffect::LoanRatePermille,
     "loan_rate_permille",
     kTreasuryEffects,
     kCourseEffects | kOrderEffects,
     0,
     2000},
    {PortfolioEffect::LoanLimitPermille, "loan_limit_permille", kTreasuryEffects, kCourseEffects, 0, 2000},
    {PortfolioEffect::DeferQuotaDays, "defer_quota_days", kTreasuryEffects, kOrderEffects, 0, 36500},
    {PortfolioEffect::LoanKop, "loan_kop", kTreasuryEffects, kOrderEffects, 0, 100000000},
    {PortfolioEffect::CorruptionPermille,
     "corruption_permille",
     kTreasuryEffects | kProvinceEffects,
     kCourseEffects | kOrderEffects,
     -1000,
     1000},
    {PortfolioEffect::Control,
     "control",
     kTreasuryEffects | kProvinceEffects,
     kCourseEffects | kOrderEffects,
     -100,
     100},
    {PortfolioEffect::TaxShift, "tax_shift", kProvinceEffects, kCourseEffects, -1, 1},
    {PortfolioEffect::Unrest, "unrest", kProvinceEffects, kCourseEffects | kOrderEffects, -100, 100},
    {PortfolioEffect::Mood, "mood", kProvinceEffects, kCourseEffects, -100, 100},
    {PortfolioEffect::FeedingPermille, "feeding_permille", kProvinceEffects, kCourseEffects, 0, 1000},
    {PortfolioEffect::EducationFocus, "education_focus", kEducationEffects, kCourseEffects, 0, 4},
    {PortfolioEffect::EducationRatePermille,
     "education_rate_permille",
     kEducationEffects,
     kCourseEffects,
     0,
     2000},
    {PortfolioEffect::NobilityOpinionX100,
     "nobility_opinion_x100",
     kEducationEffects,
     kCourseEffects,
     -10000,
     10000},
    {PortfolioEffect::Opinion, "opinion", kEducationEffects, kOrderEffects, -100, 100},
    {PortfolioEffect::Education, "education", kEducationEffects, kOrderEffects, 0, 100},
    {PortfolioEffect::Stress, "stress", kEducationEffects, kOrderEffects, 0, 100},
}};
using PortfolioEffects = std::map<PortfolioEffect, std::int64_t>;
struct PortfolioCourseDef {
    std::string id;
    std::uint8_t rollback_to = 0;
    PortfolioTarget target = PortfolioTarget::None;
    PortfolioEffects mods;
    std::int32_t favor_per_month_x100 = 0, noise_x100 = 0, target_opinion = 0;
    bool operator==(const PortfolioCourseDef&) const = default;
};
struct PortfolioOrderCost {
    economy::Kopecks money_kop = 0;
    std::int32_t influence_x100 = 0, favor_x100 = 0, fee_permille = 0;
    bool operator==(const PortfolioOrderCost&) const = default;
};
struct PortfolioOrderDef {
    std::string id;
    PortfolioTarget target = PortfolioTarget::None;
    PortfolioOrderCost cost;
    std::int32_t cooldown_days = 0, noise_x100 = 0, min_unrest = 0;
    bool ai_only = false;
    PortfolioEffects effect;
    bool operator==(const PortfolioOrderDef&) const = default;
};
struct PortfolioDef {
    std::string id;
    std::uint8_t office = 0, skill = 0, default_course = 0;
    PortfolioDomain domain = PortfolioDomain::Treasury;
    std::int32_t weight = 0, inertia_months = 0;
    Date from_date = kNoDate;
    std::vector<PortfolioCourseDef> courses;
    std::vector<PortfolioOrderDef> orders;
    bool operator==(const PortfolioDef&) const = default;
};
// One numeric definition feeds defaults, validation and the typed content reader.
#define PAT_PORTFOLIO_BALANCE_FIELDS(X)                                                                      \
    X(course_change_cooldown_days, 90, 0, 36500)                                                             \
    X(full_at, 700, 1, 1000)                                                                                 \
    X(refuse_below, 300, 0, 1000)                                                                            \
    X(skill_power_per_level, 40, 0, 100)                                                                     \
    X(skill_cost_per_level, 30, 0, 100)                                                                      \
    X(skill_cd_per_level, 25, 0, 100)                                                                        \
    X(inertia_power_permille, 800, 0, 1000)                                                                  \
    X(heat_days, 180, 1, 36500)                                                                              \
    X(pressure_free, 20, 0, 10000)                                                                           \
    X(suspicion_per_pt_permille, 60, 0, 1000)                                                                \
    X(suspicion_month_cap, 5, 0, 100)                                                                        \
    X(envy_free, 15, 0, 10000)                                                                               \
    X(envy_max_rivals, 12, 0, 1000)                                                                          \
    X(envy_cap, 2, 0, 100)                                                                                   \
    X(convexity_permille, 250, 0, 10000)                                                                     \
    X(hostile_opinion, -15, -100, 100)
struct PortfolioRules {
#define PAT_FIELD(name, value, lo, hi) std::int32_t name = value;
    PAT_PORTFOLIO_BALANCE_FIELDS(PAT_FIELD)
#undef PAT_FIELD
    std::array<std::int32_t, 3> bands{20, 40, 60};
    std::vector<PortfolioDef> portfolios;
    static PortfolioRules defaults();
    const PortfolioDef* find(std::uint8_t office) const noexcept;
    bool operator==(const PortfolioRules&) const = default;
};
/// Validates standalone rules; content adds office/skill references and source positions.
[[nodiscard]] core::Result<void, CourtRulesError> validate(const PortfolioRules& rules);
}  // namespace pat::sim
