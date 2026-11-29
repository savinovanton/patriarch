#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/economy/types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Rules of religion and the Church (E31-T04, docs/dev/religion-model.md section 17, ADR-0015): Church
// metrics, agenda and policy, the Council with the emperor's consent, the house stance and its price,
// favour and donations, faith shares, the economy effects and the AI utility. Every number is a
// proposal `[предл.]` from the model; the data lives in data/balance/religion.pd and
// data/religion/faiths.pd. The rules are loaded on their own (content::load_religion_content) and join the
// compatibility hash only when the religion systems are installed (E31-T17).

namespace pat::sim::religion {

/// Faith status (religion-model.md section 3); numeric values are stable.
enum class FaithStatus : std::uint8_t { Official = 1, Tolerated = 2, Persecuted = 3, Forbidden = 4 };
inline constexpr std::array<std::string_view, 4> kFaithStatusNames{
    "official", "tolerated", "persecuted", "forbidden"};

/// Head of the Church: index 0 Locum, 1 Patriarch, 2 Synod (`HeadForm` 1...3).
inline constexpr std::array<std::string_view, 3> kHeadNames{"locum", "patriarch", "synod"};
/// Council outcomes and veto penalties (section 6.4).
inline constexpr std::array<std::string_view, 4> kOutcomeNames{
    "elected", "synod_established", "veto_patriarch", "veto_synod"};
/// Emperor's consent per Council form (section 6.3).
inline constexpr std::array<std::string_view, 2> kConsentNames{"patriarch", "synod"};
/// House stance prices: index 0 schism, 1 return to support (section 7.2).
inline constexpr std::array<std::string_view, 2> kStanceCostNames{"schism", "support"};
/// Church policy levels 0 tolerance, 1 normal, 2 persecution (section 5.3).
inline constexpr std::size_t kPolicyLevels = 3;
/// Format limits (section 4): faiths fit a `u8` registry of 16, shares have 4 slots, the log 64 entries.
inline constexpr std::int32_t kMaxFaiths = 16;
inline constexpr std::int32_t kMaxShareSlots = 4;
inline constexpr std::int32_t kMaxLogEntries = 64;

// X(member prefix, block path, field, default, min, max). The member is `prefix_field`.
#define PAT_RELIGION_BALANCE_FIELDS(X)                                                                       \
    X(church, "church", inertia_pm, 50, 1, 1000)                                                             \
    X(church, "church", crisis_phase, 2, 1, 3)                                                               \
    X(targets, "church.targets", authority_base, 50, 0, 100)                                                 \
    X(targets, "church.targets", authority_unity_pm, 300, -1000, 1000)                                       \
    X(targets, "church.targets", authority_dependence_pm, -200, -1000, 1000)                                 \
    X(targets, "church.targets", unity_base, 60, 0, 100)                                                     \
    X(targets, "church.targets", unity_ob_k, -50, -1000, 1000)                                               \
    X(targets, "church.targets", dependence_base, 45, 0, 100)                                                \
    X(targets, "church.targets", dependence_emperor_pm, 400, -1000, 1000)                                    \
    X(targets, "church.targets", dependence_emperor_pivot, 50, 0, 100)                                       \
    X(targets, "church.targets", dependence_crisis, -10, -100, 100)                                          \
    X(agenda, "church.agenda", hold_bonus, 10, 0, 100)                                                       \
    X(agenda, "church.agenda", min_months, 12, 1, 120)                                                       \
    X(agenda, "church.agenda", authority_pivot, 40, 0, 100)                                                  \
    X(agenda, "church.agenda", unity_pivot, 40, 0, 100)                                                      \
    X(agenda, "church.agenda", dependence_pivot, 50, 0, 100)                                                 \
    X(agenda, "church.agenda", restore_base, 40, -100, 100)                                                  \
    X(agenda, "church.agenda", restore_authority_pm, 500, -1000, 1000)                                       \
    X(agenda, "church.agenda", restore_unity_pm, 300, -1000, 1000)                                           \
    X(agenda, "church.agenda", restore_dependence_pm, -300, -1000, 1000)                                     \
    X(agenda, "church.agenda", resist_dependence_pm, 800, -1000, 1000)                                       \
    X(agenda, "church.agenda", resist_pivot, 40, 0, 100)                                                     \
    X(agenda, "church.agenda", resist_synod, -15, -100, 100)                                                 \
    X(agenda, "church.agenda", suppress_ob_pm, 200, 0, 1000)                                                 \
    X(agenda, "church.agenda", suppress_per_house, 15, 0, 100)                                               \
    X(agenda, "church.agenda", suppress_house_cap, 2, 0, 100)                                                \
    X(agenda, "church.agenda", suppress_authority_pm, 200, -1000, 1000)                                      \
    X(agenda, "church.agenda", suppress_dependence_pm, 300, -1000, 1000)                                     \
    X(policy, "church.policy", lock_months, 24, 1, 120)                                                      \
    X(policy, "church.policy", tolerance_authority_below, 25, 0, 100)                                        \
    X(policy, "church.policy", persecution_authority_min, 40, 0, 100)                                        \
    X(policy, "church.policy", persecution_dependence_min, 50, 0, 100)                                       \
    X(conflict, "church.conflict", dependence_pm, 500, 0, 1000)                                              \
    X(conflict, "church.conflict", dependence_pivot, 50, 0, 100)                                             \
    X(conflict, "church.conflict", persecution, 10, 0, 100)                                                  \
    X(conflict, "church.conflict", ob_divisor, 20, 1, 1000)                                                  \
    X(conflict, "church.conflict", veto_decay, 2, 0, 100)                                                    \
    X(council, "council", threshold, 200, 1, 10000)                                                          \
    X(council, "council", grace_months, 24, 0, 240)                                                          \
    X(council, "council", duration_days, 90, 1, 365)                                                         \
    X(council, "council", vacancy_delay_days, 30, 1, 365)                                                    \
    X(council, "council", lapse_days, 180, 1, 730)                                                           \
    X(council, "council", cooldown_months, 36, 1, 240)                                                       \
    X(council, "council", lapse_cooldown_months, 12, 1, 240)                                                 \
    X(council, "council", pressure_decay_pm, 500, 0, 1000)                                                   \
    X(council, "council", patriarch_favor_cost, 2, 0, 100)                                                   \
    X(council, "council", support_x100_per_rub, 10, 0, 1000)                                                 \
    X(council, "council", ai_donation_rub, 50, 1, 1000000)                                                   \
    X(council, "council", ai_piety_min, 70, 0, 100)                                                          \
    X(council, "council", ai_reserve_mult, 6, 1, 100)                                                        \
    X(pressure, "council.pressure", patriarch_authority_pivot, 50, 0, 100)                                   \
    X(pressure, "council.pressure", patriarch_unity_pm, 500, -1000, 1000)                                    \
    X(pressure, "council.pressure", patriarch_unity_pivot, 45, 0, 100)                                       \
    X(pressure, "council.pressure", patriarch_dependence_pm, -500, -1000, 1000)                              \
    X(pressure, "council.pressure", patriarch_dependence_pivot, 50, 0, 100)                                  \
    X(pressure, "council.pressure", patriarch_agenda, 10, 0, 100)                                            \
    X(pressure, "council.pressure", synod_dependence_pivot, 60, 0, 100)                                      \
    X(pressure, "council.pressure", synod_authority_pm, 500, -1000, 1000)                                    \
    X(pressure, "council.pressure", synod_authority_pivot, 50, 0, 100)                                       \
    X(pressure, "council.pressure", synod_emperor_pm, 500, -1000, 1000)                                      \
    X(pressure, "council.pressure", synod_emperor_pivot, 60, 0, 100)                                         \
    X(stance, "stance", transition_months, 6, 1, 60)                                                         \
    X(stance, "stance", cooldown_years, 5, 0, 50)                                                            \
    X(stance, "stance", cancel_cooldown_months, 12, 0, 120)                                                  \
    X(stance, "stance", schism_start_favor, -20, -100, 0)                                                    \
    X(favor, "favor", baseline_support, 50, 0, 100)                                                          \
    X(favor, "favor", baseline_schism, 0, 0, 100)                                                            \
    X(favor, "favor", schism_cap, 30, 0, 100)                                                                \
    X(favor, "favor", inertia_pm, 100, 0, 1000)                                                              \
    X(favor, "favor", piety_k_pm, 40, 0, 1000)                                                               \
    X(favor, "favor", piety_pivot, 50, 0, 100)                                                               \
    X(favor, "favor", band_low, 30, 0, 100)                                                                  \
    X(favor, "favor", band_high, 70, 0, 100)                                                                 \
    X(donation, "favor.donation", min_rub, 10, 1, 1000000)                                                   \
    X(donation, "favor.donation", per_rub_pm, 40, 0, 1000)                                                   \
    X(donation, "favor.donation", cap, 10, 1, 100)                                                           \
    X(donation, "favor.donation", cooldown_days, 30, 0, 365)                                                 \
    X(shares, "shares", owner_pull_micro, 1000, 0, 1000000)                                                  \
    X(shares, "shares", diffusion_pm, 5, 0, 1000)                                                            \
    X(shares, "shares", persecution_micro, 1000, 0, 1000000)                                                 \
    X(shares, "shares", floor_pm, 20, 0, 1000)                                                               \
    X(shares, "shares", minority_pm, 100, 0, 1000)                                                           \
    X(shares, "shares", dominance_pm, 500, 0, 1000)                                                          \
    X(effects, "effects", conflict_min, -10, -100, 100)                                                      \
    X(effects, "effects", conflict_max, 30, -100, 100)                                                       \
    X(ai, "ai", period_months, 6, 1, 120)                                                                    \
    X(ai, "ai", threshold, 20, 1, 1000)                                                                      \
    X(ai, "ai", cost, 40, 0, 1000)                                                                           \
    X(ai, "ai", grievance_pm, 300, 0, 1000)                                                                  \
    X(ai, "ai", grievance_pivot, 50, 0, 100)                                                                 \
    X(ai, "ai", disgrace, 10, 0, 100)                                                                        \
    X(ai, "ai", estates_divisor, 20, 1, 1000)                                                                \
    X(ai, "ai", pressure_emperor_pm, 300, 0, 1000)                                                           \
    X(ai, "ai", pressure_persecution, 10, 0, 100)                                                            \
    X(marriage, "marriage", mixed_penalty, 20, 0, 100)                                                       \
    X(marriage, "marriage", mixed_favor, -5, -100, 0)                                                        \
    X(blessing, "blessing", soften_min, 40, 0, 100)                                                          \
    X(limits, "limits", faiths_max, 16, 1, kMaxFaiths)                                                       \
    X(limits, "limits", share_slots, 4, 1, kMaxShareSlots)                                                   \
    X(limits, "limits", log_entries, 64, 1, kMaxLogEntries)

/// Per head form: additions to the metric targets (points) and the blessing multiplier (section 5.1, 11.3).
#define PAT_RELIGION_HEAD_FIELDS(X)                                                                          \
    X(authority, -100, 100)                                                                                  \
    X(unity, -100, 100)                                                                                      \
    X(dependence, -100, 100)                                                                                 \
    X(blessing_pm, 0, 1000)

/// Metric shifts of a Council outcome (points; section 6.4). `veto_heat` adds to the veto heat.
#define PAT_RELIGION_OUTCOME_FIELDS(X)                                                                       \
    X(authority, -100, 100)                                                                                  \
    X(unity, -100, 100)                                                                                      \
    X(dependence, -100, 100)                                                                                 \
    X(veto_heat, 0, 100)

/// The emperor's consent in ‰ (section 6.3); `piety_k` applies only above the pivot when `piety_one_sided`.
#define PAT_RELIGION_CONSENT_FIELDS(X)                                                                       \
    X(base, 0, 1000)                                                                                         \
    X(emperor_k, -100, 100)                                                                                  \
    X(emperor_pivot, 0, 100)                                                                                 \
    X(piety_k, -100, 100)                                                                                    \
    X(piety_pivot, 0, 100)                                                                                   \
    X(crisis, -1000, 1000)                                                                                   \
    X(authority_k, -100, 100)                                                                                \
    X(authority_pivot, 0, 100)                                                                               \
    X(support_k, 0, 100)                                                                                     \
    X(support_cap, 0, 1000)                                                                                  \
    X(min_pm, 0, 1000)                                                                                       \
    X(max_pm, 0, 1000)

/// Price of a completed stance change (section 7.2): favour becomes `favor`, the rest are deltas.
#define PAT_RELIGION_STANCE_COST_FIELDS(X)                                                                   \
    X(favor, 0, 100)                                                                                         \
    X(emperor_favor, -100, 0)                                                                                \
    X(honor, -1000, 0)                                                                                       \
    X(unity, -100, 0)

struct HeadRule {
#define PAT_REL_DECLARE(name, lo, hi) std::int32_t name = 0;
    PAT_RELIGION_HEAD_FIELDS(PAT_REL_DECLARE)
#undef PAT_REL_DECLARE
    bool operator==(const HeadRule&) const = default;
};

struct OutcomeRule {
#define PAT_REL_DECLARE(name, lo, hi) std::int32_t name = 0;
    PAT_RELIGION_OUTCOME_FIELDS(PAT_REL_DECLARE)
#undef PAT_REL_DECLARE
    bool operator==(const OutcomeRule&) const = default;
};

struct ConsentRule {
#define PAT_REL_DECLARE(name, lo, hi) std::int32_t name = 0;
    PAT_RELIGION_CONSENT_FIELDS(PAT_REL_DECLARE)
#undef PAT_REL_DECLARE
    bool piety_one_sided = false;
    bool operator==(const ConsentRule&) const = default;
};

struct StanceCost {
#define PAT_REL_DECLARE(name, lo, hi) std::int32_t name = 0;
    PAT_RELIGION_STANCE_COST_FIELDS(PAT_REL_DECLARE)
#undef PAT_REL_DECLARE
    std::uint8_t faith = 0;  ///< FaithDef::id the house adopts
    bool operator==(const StanceCost&) const = default;
};

/// Economy effects of faith for one population group (section 10): mismatch weight, persecution weight
/// per policy level and whether the faith tax multiplier applies (payers: townsfolk, peasants, cossacks).
struct GroupEffect {
    std::int32_t mismatch = 0;
    std::array<std::int32_t, kPolicyLevels> persecution{};
    bool taxed = false;
    bool operator==(const GroupEffect&) const = default;
};

/// One faith of data/religion/faiths.pd (section 17). `id` is the stable `u8` code (1...16).
struct FaithDef {
    std::string key;
    std::uint8_t id = 0;
    std::string family;
    FaithStatus status = FaithStatus::Official;
    std::int32_t cohesion = 0;                                ///< points of mood bonus for its believers
    std::array<std::int32_t, kPolicyLevels> tax_factor_pm{};  ///< tax multiplier ‰ per policy level
    bool mixed_marriage = false;  ///< marriages with other faiths of the family are allowed
    bool operator==(const FaithDef&) const = default;
};

/// `faith_schism` hint of an E7 trait for the AI stance utility (section 12.1).
struct TraitHint {
    std::string trait;
    std::int32_t faith_schism = 0;
    bool operator==(const TraitHint&) const = default;
};

struct ReligionRules {
#define PAT_REL_DECLARE(prefix, path, name, def, lo, hi) std::int32_t prefix##_##name = def;
    PAT_RELIGION_BALANCE_FIELDS(PAT_REL_DECLARE)
#undef PAT_REL_DECLARE
    bool policy_crisis_overrides_lock = false;
    std::array<HeadRule, kHeadNames.size()> heads{};
    std::array<OutcomeRule, kOutcomeNames.size()> outcomes{};
    std::array<ConsentRule, kConsentNames.size()> consent{};
    std::array<StanceCost, kStanceCostNames.size()> stance_costs{};
    std::array<GroupEffect, economy::kGroupCount> groups{};
    std::vector<FaithDef> faiths;        ///< sorted by id
    std::vector<TraitHint> trait_hints;  ///< sorted by trait

    [[nodiscard]] static ReligionRules defaults();
    /// Canonical typed hash; compatibility key 27 and installation belong to E31-T17.
    [[nodiscard]] std::uint64_t hash() const noexcept;
    /// The faith with this key, or nullptr.
    [[nodiscard]] const FaithDef* find_faith(std::string_view key) const noexcept;
    bool operator==(const ReligionRules&) const = default;
};

struct ReligionRulesError {
    std::string message, field;
};

/// Ranges and cross-field consistency. Faith errors use the field path `faiths.<key>.<field>`.
[[nodiscard]] core::Result<void, ReligionRulesError> validate(const ReligionRules& rules);

}  // namespace pat::sim::religion
