#include "pat/sim/court/servants.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>

namespace pat::sim::court {

std::optional<Servant> servant_in_role(const World& world, DynastyId house, ServantRole role) {
    if (!world.exists(house) || world.court().servants.size() == 0)
        return {};
    const auto ids = world.court_servants_of(house, role);
    return ids.empty() ? std::nullopt : world.find_court_servant(ids.front());
}

bool unreliable_servant(const CourtRules& rules, const Servant& servant) noexcept {
    return servant.loyalty < rules.balance.unreliable_below;
}

bool servant_retired(const CourtRules& rules, int birth_year, int year) noexcept {
    return year - birth_year > rules.balance.retire_age;
}

std::int32_t betrayal_permille(const CourtRules& rules,
                               const Servant& servant,
                               economy::Kopecks bribe,
                               std::uint8_t secrecy) noexcept {
    const auto& b = rules.balance;
    const auto gap = std::max(0, 50 - servant.loyalty);
    const auto base = b.betrayal_base_permille + gap * b.betrayal_per_gap_permille -
                      secrecy * b.betrayal_per_secrecy_permille;
    const auto units = std::max<economy::Kopecks>(0, bribe) / b.betrayal_bribe_unit_kop;
    const auto total =
        economy::saturating_add(base, economy::saturating_mul(units, b.betrayal_per_unit_permille));
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(total, 0, 1000));
}

StewardEffect
steward_effect(const World& world, const CourtRules& rules, DynastyId house, bool has_administrator) {
    const auto steward = servant_in_role(world, house, ServantRole::Steward);
    if (!steward)
        return {};
    const auto skill = steward->skill - 10;
    const auto divisor = has_administrator ? 2 : 1;
    const auto points = std::int64_t{rules.balance.steward_control_per_skill_x100} * skill;
    // Divide once in the target unit to keep odd half-bonuses until the last conversion.
    const auto raw = points * core::Fixed32::one_raw / (100 * divisor);
    return {core::Fixed32::from_raw(static_cast<std::int32_t>(raw)),
            -rules.balance.steward_corruption_per_skill_permille * skill / divisor};
}

}  // namespace pat::sim::court
