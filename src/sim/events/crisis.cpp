#include "pat/sim/events/crisis.hpp"

#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace pat::sim::events {
namespace {
constexpr TriggerResult kAbsent{0, false};

TriggerResult points(std::int32_t hundredths) {
    return {word_from_fixed(core::Fixed64::from_ratio(hundredths, 100)), true};
}

TriggerResult number(std::int32_t n) {
    return {word_from_int(n), true};
}

TriggerResult test(bool ok) {
    return {ok ? Word{1} : Word{0}, true};
}

std::optional<std::int32_t> point_delta(std::span<const Word> args, std::size_t at) {
    if (at >= args.size())
        return {};
    const auto value = fixed_from_word(args[at]);
    constexpr auto max = core::Fixed64::from_int(crisis::kMaxPointsX100 / 100);
    if (value < -max || value > max)
        return {};
    return static_cast<std::int32_t>(economy::roubles_to_kopecks(value));
}

std::optional<std::int32_t> whole(Word word, std::int32_t min, std::int32_t max) {
    const auto n = int_from_word(word);
    if (n < min || n > max || word_from_int(n) != word)
        return {};
    return n;
}
}  // namespace

std::optional<TriggerResult>
eval_crisis(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args) {
    if (code < kValStability || code > kValInterregnumDaysLeft)
        return {};
    if (!env.world || !env.world->crisis().realm.enabled)
        return kAbsent;
    const auto& world = *env.world;
    const auto& state = world.crisis();
    const auto& realm = state.realm;
    if (scope.kind == ScopeKind::Realm) {
        switch (code) {
            case kValStability:
                return points(realm.stability_x100);
            case kValStabilityComponent: {
                if (args.empty())
                    return kAbsent;
                const auto part =
                    whole(args.front(), 0, static_cast<std::int32_t>(crisis::kComponentCount) - 1);
                return part ? points(realm.contrib_x100[static_cast<std::size_t>(*part)]) : kAbsent;
            }
            case kValCrisisPhase:
                return number(realm.phase);
            case kValEmperorHealthStage:
                return number(static_cast<std::int32_t>(realm.illness));
            case kTrigThroneVacant:
                return test(!realm.emperor.valid());
            case kValGuardControl:
                return points(realm.guard_control_x100);
            case kValEmperorAuthority:
                return points(realm.authority_x100);
            case kValInterregnumDaysLeft:
                return number(realm.interregnum_until == kNoDate
                                  ? 0
                                  : std::max(0, realm.interregnum_until - world.today()));
            default:
                return kAbsent;
        }
    }
    if (scope.kind == ScopeKind::Character) {
        const CharacterId person{scope.id};
        if (!world.exists(person))
            return kAbsent;
        switch (code) {
            case kTrigIsEmperor:
                return test(person == realm.emperor);
            case kTrigHasClaim: {
                const auto* claim = world.find_crisis_claim(person);
                return test(claim && crisis::active_claim(world, *claim));
            }
            case kTrigInPlot:
                return test(world.crisis_plot_of(person) != 0);
            case kValClaimStrength: {
                if (const auto* claim = world.find_crisis_claim(person);
                    !claim || !crisis::active_claim(world, *claim))
                    return number(0);
                if (!env.crisis)
                    return kAbsent;
                const CommandContent rules{.traits = env.traits,
                                           .succession = env.succession,
                                           .court = env.court,
                                           .crisis = env.crisis,
                                           .religion = env.religion};
                return points(crisis::claim_strength(world, person, crisis::throne_predecessor(world), rules)
                                  .strength_x100);
            }
            default:
                return kAbsent;
        }
    }
    const DynastyId house{scope.id};
    if (scope.kind != ScopeKind::Dynasty || !world.exists(house))
        return kAbsent;
    switch (code) {
        case kTrigHoldsThrone:
            return test(realm.emperor.valid() && realm.throne_house == house);
        case kValSuspicion:
            return points(world.crisis_suspicion_x100(house));
        case kTrigInPlot:
            return test(std::ranges::find(state.members, house, &crisis::PlotMember::dynasty) !=
                        state.members.end());
        case kValPlotStrength:
        case kTrigPlotKnown: {
            const auto row = std::ranges::find(state.plots, house, &crisis::Plot::organizer);
            if (code == kTrigPlotKnown)
                return test(row != state.plots.end() && row->known);
            return number(row == state.plots.end() ? 0 : crisis::plot_strength(world, row->id));
        }
        case kValStance: {
            const auto* row = world.find_crisis_stance(house);
            return number(row ? static_cast<std::int32_t>(row->stance) : 0);
        }
        default:
            return kAbsent;
    }
}

std::optional<EffectStatus> crisis_effect_commands(const EffectEnv& env,
                                                   std::uint16_t code,
                                                   Scope target,
                                                   std::span<const Word> args,
                                                   std::vector<Command>& out) {
    if (code < kEffAdjustSuspicion || code > kEffDesignateHeir)
        return {};
    const auto& context = env.triggers;
    if (!context.world || !context.world->crisis().realm.enabled)
        return EffectStatus::BadScope;
    const auto& world = *context.world;
    const auto& realm = world.crisis().realm;
    const auto issue = [&](CommandPayload payload, DynastyId actor = {}) {
        out.push_back({actor, std::move(payload)});
        return EffectStatus::Issued;
    };
    const auto person_at = [&](std::size_t index) {
        const auto slot = effect_scope_arg(args, index, ScopeKind::Character);
        return slot && !slot->empty() ? CharacterId{slot->id} : CharacterId{};
    };
    if (code == kEffAdjustRealm || code == kEffSetRealmFlag || code == kEffAdjustGuardControl) {
        if (target.kind != ScopeKind::Realm)
            return EffectStatus::BadScope;
        if (code == kEffAdjustGuardControl) {
            const auto shift = point_delta(args, 0);
            if (!shift || !context.court || !context.crisis)
                return EffectStatus::BadArgument;
            return issue(crisis::adjust_guard_control(world, *context.court, *context.crisis, *shift, out));
        }
        if (args.size() < 2)
            return EffectStatus::BadArgument;
        if (code == kEffSetRealmFlag) {
            const auto flag = whole(args[0], 0, 1);
            if (!flag || (args[1] != 0 && args[1] != 1))
                return EffectStatus::BadArgument;
            return issue(cmd::SetRealmInput{static_cast<std::uint8_t>(args[1] ? 5 : 6),
                                            1,
                                            *flag == 0 ? crisis::kRealmSovereignAway : crisis::kRealmAtWar});
        }
        const auto input = whole(args[0], 0, 3);
        const auto delta = point_delta(args, 1);
        if (!input || !delta)
            return EffectStatus::BadArgument;
        return issue(cmd::SetRealmInput{static_cast<std::uint8_t>(*input + 1), 2, *delta});
    }
    if (code == kEffPressClaim || code == kEffTransferThrone) {
        const CharacterId person{target.id};
        if (target.kind != ScopeKind::Character || !world.exists(person))
            return EffectStatus::BadScope;
        if (code == kEffTransferThrone) {
            const auto to = person_at(0);
            if (!env.historical_anchor || !to.valid() || !world.event_state().meta.anchors_enabled)
                return EffectStatus::BadArgument;
            return issue(
                cmd::TransferThrone{to, crisis::kAnchorTransfer, 0, crisis::InterregnumReason::None});
        }
        if (args.empty())
            return EffectStatus::BadArgument;
        const auto basis = whole(args[0], 0, 3);
        if (!basis)
            return EffectStatus::BadArgument;
        return issue(cmd::PressClaim{person, static_cast<crisis::ClaimBasis>(*basis + 1), 0},
                     world.characters().dynasty[person.index()]);
    }
    const DynastyId house{target.id};
    if (target.kind != ScopeKind::Dynasty || !world.exists(house))
        return EffectStatus::BadScope;
    switch (code) {
        case kEffAdjustSuspicion: {
            const auto delta = point_delta(args, 0);
            const auto reason =
                whole(effect_arg(args, 1), 0, static_cast<std::int32_t>(crisis::SuspicionReason::Front));
            if (!delta || !reason)
                return EffectStatus::BadArgument;
            out.push_back(crisis::change_suspicion(house,
                                                   *delta,
                                                   *reason == 0
                                                       ? crisis::SuspicionReason::Event
                                                       : static_cast<crisis::SuspicionReason>(*reason)));
            return EffectStatus::Issued;
        }
        case kEffStartPlot: {
            const auto candidate = person_at(0);
            const auto chosen = effect_scope_arg(args, 1, ScopeKind::Character);
            if (!chosen || !candidate.valid())
                return EffectStatus::BadArgument;
            const auto organizer =
                chosen->empty() ? world.dynasties().head[house.index()] : CharacterId{chosen->id};
            return issue(
                cmd::StartPlot{crisis::PlotKind::ChangeSovereign, candidate, realm.emperor, organizer},
                house);
        }
        case kEffJoinPlot: {
            const auto plot = whole(effect_arg(args, 0), 1, std::numeric_limits<std::int32_t>::max());
            const auto member = person_at(1);
            if (!plot || !member.valid() || (game::is_player(world, house) && !env.player_choice))
                return EffectStatus::BadArgument;
            return issue(cmd::JoinPlot{static_cast<crisis::PlotId>(*plot), house, member, 0}, house);
        }
        case kEffDesignateHeir:
            if (!realm.emperor.valid() || realm.throne_house != house)
                return EffectStatus::BadScope;
            return character_effect_commands(env, kEffSetHeir, target, args, out);
        default:
            return {};
    }
}

}  // namespace pat::sim::events
