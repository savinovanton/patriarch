#include "pat/core/assert.hpp"
#include "pat/sim/court/office_effects.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <ranges>

#include "crisis_points.hpp"

namespace pat::sim::crisis {
namespace {

using GuardControl = cmd::SetGuardControl;

GuardControl projected_guard_control(const World& world, std::span<const Command> earlier) {
    for (const auto& pending : earlier | std::views::reverse) {
        if (const auto* control = std::get_if<GuardControl>(&pending.payload);
            control != nullptr && validate_realm_command(world, pending.actor, *control)) {
            return *control;
        }
    }
    const auto& realm = world.crisis().realm;
    return {realm.guard_control_x100, realm.guard_shift_x100};
}

}  // namespace

const OfficeDef* capital_guard_office(const CourtRules& court) {
    // E10 also marks generals as guard commanders. Only the colonels hold the capital's guard seats.
    const auto colonel = std::ranges::find_if(
        court.offices, [](const OfficeDef& office) { return office.id == "guards_colonel"; });
    return colonel != court.offices.end() && colonel->seats.rule == SeatRule::Fixed ? &*colonel : nullptr;
}

std::int32_t calculate_guard_control(const World& world,
                                     const CourtRules& court,
                                     const CrisisRules& rules,
                                     std::int32_t shift_x100,
                                     economy::Breakdown* explanation) {
    const auto& balance = rules.balance;
    const auto base = balance.guard_base * 100;
    const auto pay = world.treasury(economy::AccountRef::crown()) < 0 ? balance.guard_unpaid * 100 : 0;

    std::int32_t seats_x1000 = 0;
    if (const auto* colonel = capital_guard_office(court)) {
        const RealmEmperorSource emperor;
        for (std::int32_t seat = 0; seat < colonel->seats.slots; ++seat) {
            const auto loyalty = court::guard_commander_loyalty(
                world, court, colonel->slot, static_cast<std::uint32_t>(seat), &emperor);
            seats_x1000 += loyalty ? *loyalty * balance.guard_loyalty_pm
                                   : balance.guard_empty_seat * economy::kPermilleOne;
        }
    }
    // Preserve fractional seat contributions until the total is stored in hundredths.
    const auto total_x1000 = (std::int64_t{base} + pay + shift_x100) * 10 + seats_x1000;
    const auto value =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(total_x1000 / 10, 0, kMaxPointsX100));
    if (explanation != nullptr) {
        explanation->begin(16410, economy::Unit::Points, points_raw(value));
        explanation->add_term(economy::kRootNode, 16411, points_raw(base));
        explanation->add_term(economy::kRootNode,
                              16412,
                              std::int64_t{seats_x1000} * core::Fixed32::one_raw / economy::kPermilleOne);
        explanation->add_term(economy::kRootNode, 16413, points_raw(pay));
        explanation->add_term(economy::kRootNode, 16414, points_raw(shift_x100));
        explanation->add_remainder(economy::kRootNode, 16415);
    }
    return value;
}

cmd::SetGuardControl adjust_guard_control(const World& world,
                                          const CourtRules& court,
                                          const CrisisRules& rules,
                                          std::int32_t delta_x100,
                                          std::span<const Command> earlier) {
    const auto previous = projected_guard_control(world, earlier);
    const auto sum = std::int64_t{previous.shift_x100} + delta_x100;
    const auto shift =
        static_cast<std::int32_t>(std::clamp<std::int64_t>(sum, -kMaxPointsX100, kMaxPointsX100));
    return {calculate_guard_control(world, court, rules, shift), shift, GuardControl::kShift};
}

std::optional<cmd::SetGuardControl> monthly_guard_control(const World& world,
                                                          const CourtRules& court,
                                                          const CrisisRules& rules,
                                                          std::span<const Command> earlier) {
    const auto previous = projected_guard_control(world, earlier);
    const auto decay = rules.balance.guard_shift_decay * 100;
    const auto shift = previous.shift_x100 - std::clamp(previous.shift_x100, -decay, decay);
    const auto value = calculate_guard_control(world, court, rules, shift);
    if (shift == previous.shift_x100 && value == previous.value_x100) {
        return std::nullopt;
    }
    return GuardControl{value, shift, GuardControl::kMonthly};
}

core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetGuardControl& command) {
    using Result = core::Result<void, CommandError>;
    if (actor.valid()) {
        return Result::err({Rejection::NotAuthorized, "guard control is system only"});
    }
    if (!world.crisis().realm.enabled) {
        return Result::err({Rejection::InvalidState, "realm disabled"});
    }
    if (command.value_x100 < 0 || command.value_x100 > kMaxPointsX100 ||
        command.shift_x100 < -kMaxPointsX100 || command.shift_x100 > kMaxPointsX100 ||
        (command.reason != GuardControl::kMonthly && command.reason != GuardControl::kShift)) {
        return Result::err({Rejection::InvalidArgument, "invalid guard control"});
    }
    return Result::ok();
}

void apply_realm_command(World& world, const cmd::SetGuardControl& command) {
    auto realm = world.crisis().realm;
    realm.guard_control_x100 = command.value_x100;
    realm.guard_shift_x100 = command.shift_x100;
    PAT_VERIFY(world.set_crisis_realm(realm));
}

}  // namespace pat::sim::crisis
