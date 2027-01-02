#include "pat/sim/events/religion_effects.hpp"

#include "pat/sim/events/religion_triggers.hpp"
#include "pat/sim/religion/commands.hpp"
#include "pat/sim/religion/stance.hpp"

#include <limits>

namespace pat::sim::events {
namespace {
using Status = EffectStatus;
constexpr auto kScenario = static_cast<std::uint16_t>(religion::ReligionReason::Scenario);

template <class Order>
Status issue(const TriggerEnv& env, const Order& order, std::vector<Command>& out) {
    const CommandContent content{.religion = env.religion};
    if (!religion::validate_command(*env.world, {}, order, content))
        return Status::BadArgument;
    out.push_back({{}, order});
    return Status::Issued;
}
}  // namespace

std::optional<EffectStatus> religion_effect_commands(const EffectEnv& env,
                                                     std::uint16_t code,
                                                     Scope target,
                                                     std::span<const Word> args,
                                                     std::vector<Command>& out) {
    if (code < kEffSetFaithStance || code > kEffAddCouncilSupport)
        return {};
    const auto& triggers = env.triggers;
    if (!triggers.world || !triggers.world->religion_enabled())
        return Status::BadScope;
    const auto& world = *triggers.world;
    const bool dynasty = code == kEffSetFaithStance || code == kEffAddChurchFavor;
    const bool province = code == kEffAddFaithShare;
    if (dynasty    ? target.kind != ScopeKind::Dynasty || !world.exists(DynastyId(target.id))
        : province ? target.kind != ScopeKind::Province || !world.exists(ProvinceId(target.id))
                   : target.kind != ScopeKind::Realm || target.id != 0)
        return Status::BadScope;
    const auto count = code == kEffAdjustChurchState || code == kEffSetChurchPolicy || province ? 2U : 1U;
    if (args.size() != count)
        return Status::BadArgument;

    switch (code) {
        case kEffSetFaithStance: {
            const auto stance = whole_argument(args[0], 0, 1);
            if (!stance)
                return Status::BadArgument;
            const CommandContent content{.religion = triggers.religion};
            const auto target_stance = static_cast<religion::FaithStance>(*stance + 1);
            const auto* cost = religion::stance_cost(religion::rules_for(content), target_stance);
            if (!cost)
                return Status::BadArgument;
            return issue(triggers,
                         cmd::ApplyFaithStance{DynastyId(target.id),
                                               static_cast<std::uint8_t>(target_stance),
                                               cost->faith,
                                               cmd::ApplyFaithStance::kEvent},
                         out);
        }
        case kEffAddChurchFavor: {
            const auto delta = point_delta(args, 0);
            if (!delta)
                return Status::BadArgument;
            return issue(triggers, cmd::AdjustChurchFavor{DynastyId(target.id), *delta, kScenario}, out);
        }
        case kEffAdjustChurchState:
        case kEffAddCouncilSupport: {
            cmd::AdjustChurchState order;
            order.kind = cmd::AdjustChurchState::kDelta;
            if (code == kEffAddCouncilSupport) {
                // Support may exceed 100 points; its command checks the nonnegative int32 total.
                constexpr auto limit = std::numeric_limits<std::int32_t>::max() / 100;
                const auto points = whole_argument(args[0], -limit, limit);
                if (!points)
                    return Status::BadArgument;
                order.field = cmd::AdjustChurchState::kCouncilSupport;
                order.delta_x100 = *points * 100;
            } else {
                const auto field = whole_argument(args[0], 0, 3);
                const auto delta = point_delta(args, 1);
                if (!field || !delta)
                    return Status::BadArgument;
                order.field = static_cast<std::uint8_t>(*field + 1);
                order.delta_x100 = *delta;
            }
            return issue(triggers, order, out);
        }
        case kEffSetChurchPolicy: {
            const auto level =
                whole_argument(args[0], 0, static_cast<std::int32_t>(religion::kPolicyLevels) - 1);
            const auto months = whole_argument(args[1], 0, std::numeric_limits<std::uint8_t>::max());
            if (!level || !months)
                return Status::BadArgument;
            return issue(triggers,
                         cmd::SetChurchPolicy{static_cast<std::uint8_t>(*level),
                                              static_cast<std::uint8_t>(*months),
                                              kScenario},
                         out);
        }
        case kEffAddFaithShare: {
            const auto faith = event_faith_id(world, args[0]);
            const auto delta = whole_argument(args[1], -1000, 1000);
            if (!faith || !delta)
                return Status::BadArgument;
            return issue(triggers,
                         cmd::AdjustFaithShare{
                             ProvinceId(target.id), *faith, static_cast<std::int16_t>(*delta), kScenario},
                         out);
        }
        case kEffSetChurchHead:
        case kEffOpenChurchCouncil: {
            const auto form = whole_argument(args[0], 0, 2);
            if (!form)
                return Status::BadArgument;
            cmd::AdvanceChurchHead order;
            order.form = static_cast<std::uint8_t>(*form + 1);
            order.stage = code == kEffSetChurchHead ? cmd::AdvanceChurchHead::kSetHead
                                                    : cmd::AdvanceChurchHead::kConvene;
            if (code == kEffSetChurchHead)
                order.outcome = static_cast<std::uint8_t>(religion::CouncilOutcome::EventSet);
            return issue(triggers, order, out);
        }
        default:
            return {};
    }
}
}  // namespace pat::sim::events
