#include "pat/sim/events/religion_triggers.hpp"

#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/favor.hpp"
#include "pat/sim/religion/shares.hpp"

#include <algorithm>

namespace pat::sim::events {
namespace {
constexpr TriggerResult kAbsent{0, false};

TriggerResult number(std::int64_t value) {
    return {word_from_whole(value), true};
}

TriggerResult points(std::int32_t hundredths) {
    return {word_from_fixed(core::Fixed64::from_ratio(hundredths, 100)), true};
}

TriggerResult test(bool value) {
    return {value ? Word{1} : Word{0}, true};
}

std::int32_t cooldown_months(Date today, Date until) {
    if (until == kNoDate || until <= today)
        return 0;
    const auto start = today.ymd();
    const auto end = until.ymd();
    const auto months = (end.year - start.year) * 12 + end.month - start.month;
    return months + (date_plus_months(today, months) < until ? 1 : 0);
}
}  // namespace

std::optional<std::uint8_t> event_faith_id(const World& world, Word argument) {
    const auto index = whole_argument(argument, 0, static_cast<std::int32_t>(kEventFaithKeys.size()) - 1);
    if (!world.religion_enabled() || !index)
        return {};
    const auto& keys = world.religion_context().keys;
    const auto key = kEventFaithKeys[static_cast<std::size_t>(*index)];
    const auto found = std::ranges::find(keys, key);
    if (found == keys.end() || found == keys.begin())
        return {};
    return static_cast<std::uint8_t>(found - keys.begin());
}

std::optional<TriggerResult>
eval_religion(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args) {
    if (code < kValFaithStance || code > kTrigIsOldBeliever)
        return {};
    if (!env.world || !env.world->religion_enabled())
        return kAbsent;
    const auto& world = *env.world;
    const bool faith_arg = code == kTrigHasFaith || code == kValFaithShare || code == kTrigDominantFaith;
    const bool group_arg = code == kValReligiousConflict;
    const bool form_arg = code == kValEmperorChurchConsent;
    if (args.size() != (faith_arg || group_arg || form_arg ? 1U : 0U))
        return kAbsent;
    std::uint8_t faith = 0;
    if (faith_arg) {
        const auto resolved = event_faith_id(world, args.front());
        if (!resolved)
            return kAbsent;
        faith = *resolved;
    }
    if (scope.kind == ScopeKind::Dynasty || scope.kind == ScopeKind::Character) {
        if (scope.kind == ScopeKind::Character && !world.exists(CharacterId{scope.id}))
            return kAbsent;
        const auto house = dynasty_of_scope(world, scope);
        if (!world.exists(house))
            return kAbsent;
        const auto row = world.dynasty_faith(house);
        if (code == kTrigHasFaith)
            return test(row.faith == faith);
        if (code == kTrigIsOldBeliever) {
            const auto old = event_faith_id(world, word_from_int(1));
            return old ? test(row.faith == *old) : kAbsent;
        }
        if (scope.kind == ScopeKind::Character)
            return code == kValChurchBlessing && env.religion
                       ? number(religion::church_blessing(world, *env.religion, house))
                       : kAbsent;
        switch (code) {
            case kValFaithStance:
                return number(static_cast<std::int32_t>(row.stance));
            case kValChurchFavor:
                return points(row.favor_x100);
            case kTrigInFaithTransition:
                return test(row.pending_target != 0);
            case kValFaithCooldownMonths:
                return number(cooldown_months(world.today(), row.cooldown_until));
            default:
                return kAbsent;
        }
    }
    if (scope.kind == ScopeKind::Province) {
        const ProvinceId province{scope.id};
        if (!world.exists(province) || code < kValFaithShare || code > kValReligiousConflict)
            return kAbsent;
        const auto row = world.province_faith(province);
        if (code == kValFaithShare) {
            const auto found = std::ranges::find(row.faith, faith);
            return number(found == row.faith.end()
                              ? 0
                              : row.share_pm[static_cast<std::size_t>(found - row.faith.begin())]);
        }
        if (code == kTrigDominantFaith)
            return env.religion ? test(religion::dominant_faith(row, *env.religion) == faith) : kAbsent;
        if (code == kValPersecutedShare)
            return number(religion::persecuted_share_pm(row, world.religion_context().status));
        const auto group =
            whole_argument(args.front(), 0, static_cast<std::int32_t>(economy::kGroupCount) - 1);
        return group && env.religion
                   ? TriggerResult{word_from_fixed32(
                                       religion::religion_effects(world,
                                                                  *env.religion,
                                                                  province,
                                                                  static_cast<economy::Group>(*group))
                                           .conflict),
                                   true}
                   : kAbsent;
    }
    if (scope.kind != ScopeKind::Realm || scope.id != 0)
        return kAbsent;
    const auto& church = world.religion().church;
    switch (code) {
        case kValChurchAuthority:
            return points(church.authority_x100);
        case kValChurchUnity:
            return points(church.unity_x100);
        case kValChurchDependence:
            return points(church.dependence_x100);
        case kValChurchPolicy:
            return number(static_cast<std::int32_t>(church.policy));
        case kValChurchAgenda:
            return number(static_cast<std::int32_t>(church.agenda));
        case kValChurchHeadForm:
            return number(static_cast<std::int32_t>(church.head_form));
        case kValChurchCouncilStage:
            return number(static_cast<std::int32_t>(church.council_stage));
        case kValChurchConflict:
            return env.religion ? points(religion::church_conflict_x100(
                                      church, *env.religion, world.religion().meta.ob_avg_pm))
                                : kAbsent;
        case kValEmperorChurchConsent: {
            const auto form = whole_argument(args.front(), 0, 2);
            return form && env.religion
                       ? number(religion::emperor_church_consent_pm(
                             world, static_cast<religion::HeadForm>(*form + 1), *env.religion))
                       : kAbsent;
        }
        default:
            return kAbsent;
    }
}

}  // namespace pat::sim::events
