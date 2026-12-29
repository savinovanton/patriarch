#include "pat/sim/army/front.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/events/army_effects.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <variant>

namespace pat::sim::events {
std::optional<EffectStatus> army_front_effects(const EffectEnv& env,
                                               std::uint16_t code,
                                               Scope target,
                                               std::span<const Word> args,
                                               std::vector<Command>& out) {
    if (code < kEffSetFrontState || code > kEffSetFortress)
        return {};
    const auto* world = env.triggers.world;
    if (!world || !world->army_enabled())
        return EffectStatus::BadScope;
    const CommandContent content{.army = env.triggers.army, .army_routes = env.triggers.army_routes};
    if (code == kEffSetFortress) {
        if (target.kind != ScopeKind::Province || !world->exists(ProvinceId(target.id)))
            return EffectStatus::BadScope;
        if (args.size() != 4)
            return EffectStatus::BadArgument;
        const auto level = whole_argument(args[0], 0, army::kMaxFortressLevel);
        const auto holder = whole_argument(args[1], 0, 1);
        const auto garrison = whole_argument(args[2], 0, std::numeric_limits<std::int32_t>::max());
        const auto stores = whole_argument(args[3], 0, std::numeric_limits<std::uint16_t>::max());
        if (!level || !holder || !garrison || !stores)
            return EffectStatus::BadArgument;
        const cmd::SetFortress command{ProvinceId(target.id),
                                       static_cast<std::uint8_t>(*level),
                                       *holder == 0 ? army::FortHolder::Owner : army::FortHolder::Rebels,
                                       static_cast<std::uint32_t>(*garrison),
                                       static_cast<std::uint16_t>(*stores),
                                       army::kMaxWallPm,
                                       cmd::kFortLevel | cmd::kFortHolder | cmd::kFortGarrison |
                                           cmd::kFortStores};
        if (!army::validate_command(*world, {}, command, content))
            return EffectStatus::BadArgument;
        out.push_back({{}, command});
        return EffectStatus::Issued;
    }
    if (target.kind != ScopeKind::Realm || target.id != 0)
        return EffectStatus::BadScope;
    const auto* stored = world->find_front(army::kNorthFront);
    if (!stored)
        return EffectStatus::BadScope;
    if (args.size() != 1)
        return EffectStatus::BadArgument;
    const auto& rules = army::rules_or_defaults(env.triggers.army);
    auto front = *stored;
    for (const auto& queued : out) {
        if (const auto* order = std::get_if<cmd::SetFrontState>(&queued.payload);
            order && !queued.actor.valid() && order->front == front.front)
            front = army::project_front_order(front, *order, rules, world->today());
    }
    cmd::SetFrontState command;
    command.front = front.front;
    command.reason = cmd::FrontReason::Event;
    if (code == kEffSetFrontState) {
        if (!env.historical_anchor || !world->event_state().meta.anchors_enabled)
            return EffectStatus::BadArgument;
        const auto state = whole_argument(args[0], 0, 3);
        if (!state)
            return EffectStatus::BadArgument;
        command.kind = cmd::FrontStep::State;
        command.state = static_cast<army::FrontState>(*state + 1);
        if (command.state == front.state)
            return EffectStatus::Issued;
    } else {
        const auto delta = point_delta(args, 0);
        if (!delta)
            return EffectStatus::BadArgument;
        command.kind = cmd::FrontStep::Adjust;
        command.state = front.state;
        command.pressure = front.pressure_x100;
        command.enemy = front.enemy_x100;
        command.fatigue = front.fatigue_x100;
        auto& value = code == kEffAdjustFrontPressure ? command.pressure : command.enemy;
        value = std::clamp(value + *delta, 0, army::kMaxMoraleX100);
    }
    out.push_back({{}, command});
    return EffectStatus::Issued;
}
}  // namespace pat::sim::events
