#pragma once

#include <cstdint>

namespace pat::sim {
class World;
}  // namespace pat::sim

namespace pat::sim::army {
struct ArmyRules;
struct Army;

[[nodiscard]] bool is_capital_guard(const World&, const Army&) noexcept;

struct GuardSummary {
    bool present = false;
    std::uint32_t size = 0;
    std::int32_t morale_x100 = 0;
    std::uint8_t arrears_months = 0;
    bool unreliable = false;
};

struct GuardTerms {
    std::int32_t size_x100 = 0;
    std::int32_t morale_x100 = 0;
    std::int32_t pay_x100 = 0;

    [[nodiscard]] std::int32_t total_x100() const noexcept;
};

/// Crown guards standing in the capital; split guards use manpower-weighted morale and maximum arrears.
[[nodiscard]] GuardSummary summarize_guard(const World&) noexcept;

/// Pure inputs to guard_control, in hundredths of a point (army-model section 9.11).
[[nodiscard]] GuardTerms guard_terms(const ArmyRules&, const GuardSummary&) noexcept;
/// Allegiance follows the Crown. No disband, payment, recruitment or combat takes place.
void handover_guard(World&, const ArmyRules&);
}  // namespace pat::sim::army
