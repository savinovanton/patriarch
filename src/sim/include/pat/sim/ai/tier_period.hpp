#pragma once

#include "pat/sim/ai/rules.hpp"

namespace pat::sim::ai {
/// Zero for an unknown tier; configured agents and validated rules always have a positive period.
[[nodiscard]] inline std::int32_t tier_period_days(const AiRules& rules, std::uint8_t tier) noexcept {
    switch (tier) {
        case 1:
            return rules.schedule.tier1_days;
        case 2:
            return rules.schedule.tier2_days;
        case 3:
            return rules.schedule.tier3_days;
        default:
            return 0;
    }
}
}  // namespace pat::sim::ai
