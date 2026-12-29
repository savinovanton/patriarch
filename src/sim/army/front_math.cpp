#include "pat/sim/army/front_math.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/losses.hpp"

#include <algorithm>
#include <limits>
#include <ranges>

namespace pat::sim::army {
namespace {

std::int32_t bounded(std::int64_t value) noexcept {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, kMaxMoraleX100));
}

std::int64_t aggression(const ArmyRules& rules, std::int32_t enemy) noexcept {
    return std::int64_t{enemy} * rules.front_aggr / 1000;
}

std::int64_t noise(const ArmyRules& rules, std::uint64_t roll) noexcept {
    return (static_cast<std::int64_t>(roll % 1000) - 500) * rules.front_noise_x100 / 500;
}

std::int32_t pressure_at(const ArmyRules& rules,
                         const Front& before,
                         const FrontMonth& month,
                         std::uint64_t roll) noexcept {
    return bounded(economy::saturating_sub(
        before.pressure_x100 + aggression(rules, month.next.enemy_x100) + noise(rules, roll), month.defence));
}

}  // namespace

std::int8_t front_band(const ArmyRules& rules, const Front& front, std::int32_t pressure) noexcept {
    if (!active_front(front))
        return 0;
    if (pressure >= rules.front_high)
        return 1;
    if (pressure <= rules.front_low)
        return -1;
    if (front.band > 0 && pressure > rules.front_high - rules.front_hysteresis)
        return 1;
    if (front.band < 0 && pressure < rules.front_low + rules.front_hysteresis)
        return -1;
    return 0;
}

bool possible_front_pressure(const ArmyRules& rules,
                             const Front& front,
                             const FrontMonth& month,
                             std::int32_t pressure) noexcept {
    if (!active_front(front))
        return pressure == month.next.pressure_x100;
    // The random digit was consumed on the day the order was issued. Check for an attainable
    // integer value without advancing the stream again or recalculating the deployed forces.
    const auto digits = std::views::iota(0U, 1000U);
    const auto value = [&](std::uint32_t digit) { return pressure_at(rules, front, month, digit); };
    const auto found = std::ranges::lower_bound(digits, pressure, {}, value);
    return found != digits.end() && value(*found) == pressure;
}

std::int64_t front_power(const ArmyRules& rules, const Army& army, int martial) {
    return neutral_battle_power(rules, army, martial, rules.front_supply_x100);
}

Composition front_loss(const ArmyRules& rules, const Front& front, const Army& army) {
    if (!active_front(front))
        return {};
    const auto rate = std::int64_t{rules.front_loss_base_ppm} + std::int64_t{rules.front_loss_pressure_ppm} *
                                                                    bounded(front.pressure_x100) /
                                                                    kMaxMoraleX100;
    const auto total = army_size(army.comp) * static_cast<std::uint64_t>(rate) / 1'000'000;
    return distribute_total_losses(rules, army.comp, total);
}

FrontMonth front_month(const ArmyRules& rules,
                       const Front& front,
                       std::span<const FrontForce> forces,
                       std::uint64_t roll,
                       economy::Breakdown* pressure,
                       economy::Breakdown* fatigue) {
    FrontMonth result{front};
    auto& next = result.next;
    next.losses_month = 0;
    if (!active_front(front)) {
        const auto decay = -std::int64_t{front.pressure_x100} * rules.front_peace_decay_pm / 1000;
        next.pressure_x100 = bounded(front.pressure_x100 + decay);
        next.band = 0;
        if (pressure != nullptr) {
            pressure->begin(front_term::kPressure,
                            economy::Unit::Hundredths,
                            std::int64_t{next.pressure_x100} - front.pressure_x100);
            pressure->add_term(economy::kRootNode, front_term::kDecay, decay, rules.front_peace_decay_pm);
            pressure->add_remainder(economy::kRootNode, front_term::kClamp);
        }
        if (fatigue != nullptr)
            fatigue->begin(front_term::kFatigue, economy::Unit::Hundredths, 0);
        return result;
    }

    const auto state = static_cast<std::size_t>(front.state) - 1;
    next.enemy_x100 =
        bounded(front.enemy_x100 + (std::int64_t{rules.front_enemy_base[state]} - front.enemy_x100) *
                                       rules.front_enemy_pull_pm / 1000);
    std::uint64_t losses = 0;
    for (const auto& force : forces) {
        if (force.unit == nullptr)
            continue;
        const auto contribution = economy::checked_mul_div(
            front_power(rules, *force.unit, force.martial), rules.front_effect, 1000);
        result.defence = economy::saturating_add(
            result.defence, contribution.value_or(std::numeric_limits<std::int64_t>::max()));
        losses += army_size(front_loss(rules, front, *force.unit));
    }
    next.losses_month = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(losses, std::numeric_limits<std::uint32_t>::max()));
    next.pressure_x100 = pressure_at(rules, front, result, roll);
    next.band = front_band(rules, front, next.pressure_x100);
    if (next.band != 0 && next.band != front.band)
        result.crossed = next.band;

    // MIL-A6 uses the original pressure for both casualties and the fatigue target.
    const auto war = front.state == FrontState::War ? rules.front_fatigue_war_x100 : 0;
    const auto pressure_target =
        std::int64_t{bounded(front.pressure_x100)} * rules.front_fatigue_pressure_pm / 1000;
    const auto losses_target = std::int64_t{next.losses_month} * rules.front_fatigue_losses_pm / 1000;
    const auto target = war + pressure_target + losses_target;
    const auto difference = target - front.fatigue_x100;
    const auto fatigue_delta = difference * rules.front_fatigue_pull_pm / 1000;
    next.fatigue_x100 = bounded(front.fatigue_x100 + fatigue_delta);

    if (pressure != nullptr) {
        pressure->begin(front_term::kPressure,
                        economy::Unit::Hundredths,
                        std::int64_t{next.pressure_x100} - front.pressure_x100);
        pressure->add_term(economy::kRootNode,
                           front_term::kAggression,
                           aggression(rules, next.enemy_x100),
                           rules.front_aggr);
        pressure->add_term(economy::kRootNode, front_term::kNoise, noise(rules, roll));
        pressure->add_term(economy::kRootNode, front_term::kDefence, -result.defence, rules.front_effect);
        pressure->add_remainder(economy::kRootNode, front_term::kClamp);
        PAT_ASSERT(pressure->is_consistent(), "front pressure breakdown is inconsistent");
    }
    if (fatigue != nullptr) {
        fatigue->begin(front_term::kFatigue,
                       economy::Unit::Hundredths,
                       std::int64_t{next.fatigue_x100} - front.fatigue_x100);
        const auto node = fatigue->add_term(economy::kRootNode, front_term::kTarget, target);
        fatigue->add_term(node, front_term::kTarget, war);
        fatigue->add_term(
            node, front_term::kFatiguePressure, pressure_target, rules.front_fatigue_pressure_pm);
        fatigue->add_term(node, front_term::kFatigueLosses, losses_target, rules.front_fatigue_losses_pm);
        fatigue->add_term(economy::kRootNode, front_term::kFatigue, -front.fatigue_x100);
        fatigue->add_step(
            economy::kRootNode, front_term::kFatigue, difference, fatigue_delta, rules.front_fatigue_pull_pm);
        fatigue->add_remainder(economy::kRootNode, front_term::kClamp);
        PAT_ASSERT(fatigue->is_consistent(), "front fatigue breakdown is inconsistent");
    }
    return result;
}

}  // namespace pat::sim::army
