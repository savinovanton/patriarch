#include "pat/sim/army/guard_source.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim::army {

std::int32_t GuardTerms::total_x100() const noexcept {
    return size_x100 + morale_x100 + pay_x100;
}

bool is_capital_guard(const World& world, const Army& unit) noexcept {
    const auto& meta = world.army().meta;
    return meta.enabled && meta.capital.valid() && unit.tag == ArmyTag::Guard &&
           unit.owner_kind == OwnerKind::Crown && unit.pos_kind == PosKind::InProvince &&
           unit.province == meta.capital;
}

void handover_guard(World& world, const ArmyRules& rules) {
    for (const auto& unit : world.army().armies) {
        if (!is_capital_guard(world, unit))
            continue;
        auto row = unit;
        row.commander = {};
        row.morale_x100 = rules.guard_morale_after_coup * 100;
        PAT_VERIFY(world.update_army(row));
    }
}

GuardSummary summarize_guard(const World& world) noexcept {
    GuardSummary summary;
    const auto& state = world.army();
    if (state.meta.enabled == 0 || !state.meta.capital.valid()) {
        return summary;
    }
    std::uint64_t size = 0;
    std::int64_t weighted_morale = 0;
    for (const Army& unit : state.armies) {
        if (!is_capital_guard(world, unit)) {
            continue;
        }
        const auto manpower = unit.size();
        size += manpower;
        weighted_morale += static_cast<std::int64_t>(manpower) * unit.morale_x100;
        summary.arrears_months = std::max(summary.arrears_months, unit.pay_arrears_months);
        summary.unreliable |= (unit.flags & kArmyUnreliable) != 0;
    }
    if (size != 0) {
        // World bounds each army at 40,000 people and the table at 300 rows.
        summary.present = true;
        summary.size = static_cast<std::uint32_t>(size);
        summary.morale_x100 = static_cast<std::int32_t>(weighted_morale / static_cast<std::int64_t>(size));
    }
    return summary;
}

GuardTerms guard_terms(const ArmyRules& rules, const GuardSummary& summary) noexcept {
    if (!summary.present) {
        return {rules.guard_absent_x100, 0, 0};
    }
    const auto size = static_cast<std::int64_t>(summary.size) * 1000 / rules.guard_target_size - 1000;
    const auto morale = (static_cast<std::int64_t>(summary.morale_x100) - rules.guard_morale_pivot_x100) *
                        rules.guard_morale_slope / 1000;
    return {static_cast<std::int32_t>(std::clamp<std::int64_t>(size, -1000, 500)),
            static_cast<std::int32_t>(morale),
            -rules.guard_pay_step_x100 * std::min<std::int32_t>(summary.arrears_months, 3)};
}
}  // namespace pat::sim::army
