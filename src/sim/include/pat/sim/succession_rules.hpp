#pragma once

#include "pat/sim/family/tables.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace pat::sim {

enum class FemaleSuccession : std::uint8_t { Never, IfNoAdultMale, Always };

struct RegentTraitRisk {
    std::string_view trait;
    std::int32_t permille = 0;
    [[nodiscard]] bool operator==(const RegentTraitRisk&) const = default;
};

/// Content, not World state. Defaults follow marriage-succession-model sections 8.5 and 17.3;
/// E8-T19 loads the same fields from data. Weights are per-mille, scores are whole points.
struct SuccessionRules {
    // Indexed by the stable SuccessionLaw wire value; the council and minorat remain scenario laws.
    std::array<bool, 5> reform_selectable{true, false, true, false, true};
    std::int32_t reform_cooldown_days = 1825;
    std::int64_t reform_money_kop = 30000;
    std::int32_t reform_honor = 25;
    std::int32_t reform_unity = 10;
    std::int32_t reform_first_opinion = 25;
    std::int32_t reform_other_opinion = 5;
    std::uint8_t reform_max_losers = 8;
    std::int32_t appointment_skip_unity = 3;
    std::int32_t appointment_skip_opinion = 15;
    std::int32_t disown_unity = 5;
    std::int32_t disown_opinion = 60;
    std::int32_t disown_loyalty = 30;
    std::int32_t grant_loyalty = 10;
    std::int32_t revoked_grant_loyalty = 5;
    std::int32_t land_grant_income_permille = 250;
    std::int32_t unequal_partition_unity = 5;

    FemaleSuccession female_succession = FemaleSuccession::IfNoAdultMale;
    bool illegitimate_inherit = false;
    std::int32_t adult_age = 16;
    std::int32_t female_head_honor = -10;

    std::int32_t skills_weight_permille = 400;
    std::int32_t age_weight_permille = 500;
    std::int32_t age_years_cap = 34;
    std::int32_t son_bonus = 30;
    std::int32_t daughter_bonus = 15;
    std::int32_t brother_bonus = 20;
    std::int32_t nephew_bonus = 10;
    std::int32_t opinion_weight_permille = 500;
    std::int32_t loyalty_weight_permille = 200;
    std::int32_t piety_weight_permille = 100;
    std::int32_t legitimized_penalty = 10;
    std::int32_t female_penalty = 15;
    std::int32_t council_clear_margin = 15;

    bool unpopular_dispute_enabled = true;
    std::int32_t support_loyalty_weight_permille = 500;
    std::int32_t dispute_support_threshold = -20;
    std::int32_t dispute_margin = 20;
    std::int32_t lawful_bonus = 10;
    std::int32_t appointment_bonus = 20;

    std::int32_t dispute_days = 180;
    std::int32_t dispute_monthly_unity = 2;
    std::int32_t dispute_resolution_unity = 5;
    std::int32_t dispute_loser_opinion = 20;
    std::int32_t dispute_loser_loyalty = 10;
    std::uint16_t imperial_intervention_permille = 0;

    std::array<family::RegencyKind, 5> regent_priority{family::RegencyKind::Mother,
                                                       family::RegencyKind::Guardian,
                                                       family::RegencyKind::Uncle,
                                                       family::RegencyKind::Council,
                                                       family::RegencyKind::Imperial};
    std::int32_t regency_base_permille = 15;
    std::int32_t regency_divisor = 2500;
    std::int32_t regency_unity_weight = 2;
    std::uint16_t regency_cap = 600;
    std::array<RegentTraitRisk, 2> regency_trait_risk{{{"ambitious", 40}, {"loyal", -30}}};
    std::int32_t usurpation_unity = 15;
    std::int32_t usurpation_honor = 20;
    std::int32_t usurpation_opinion = 30;
    std::int32_t dismiss_support_threshold = 60;
    std::uint16_t dismiss_risk_threshold = 100;
    std::int32_t dismiss_opinion_weight_permille = 500;
    std::int32_t dismiss_loyalty_weight_permille = 100;
    std::int32_t dismiss_unity = 5;
    std::int32_t dismiss_honor = 10;
    std::int32_t dismiss_opinion = 30;

    [[nodiscard]] static SuccessionRules defaults() noexcept { return {}; }
    [[nodiscard]] bool operator==(const SuccessionRules&) const = default;
};

[[nodiscard]] inline const SuccessionRules& succession_or_default(const SuccessionRules* rules) {
    static const auto defaults = SuccessionRules::defaults();
    return rules != nullptr ? *rules : defaults;
}

}  // namespace pat::sim
