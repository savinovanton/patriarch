#include "pat/sim/religion/commands.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/religion/church.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/religion/text.hpp"

#include <algorithm>
#include <limits>

namespace pat::sim::religion {
using Verdict = core::Result<void, CommandError>;

const ReligionRules& rules_for(const CommandContent& content) {
    if (content.religion != nullptr)
        return *content.religion;
    static const auto defaults = ReligionRules::defaults();
    return defaults;
}

namespace {
Verdict validate_rules(const World& world, const CommandContent& content) {
    if (!world.religion_enabled() || world.religion_rules_hash() != rules_for(content).hash())
        return deny(Denial::Disabled, Rejection::InvalidState);
    return Verdict::ok();
}

Verdict validate_internal(const World& world, DynastyId actor, const CommandContent& content) {
    if (actor.valid())
        return deny(Denial::NotAuthorized, Rejection::NotAuthorized);
    return validate_rules(world, content);
}
}  // namespace

Verdict deny(Denial code, Rejection reason, Date retry_on) {
    const auto value = static_cast<std::uint16_t>(code);
    return Verdict::err({reason, text_key(kDenialTexts, value).data(), value, retry_on});
}

Verdict validate_house(
    const World& world, DynastyId actor, DynastyId house, const CommandContent& content, bool internal) {
    auto result = internal ? validate_internal(world, actor, content) : validate_rules(world, content);
    if (!result)
        return result;
    if (!world.exists(house) || world.dynasty_extinct(house))
        return deny(Denial::NoHouse, Rejection::UnknownEntity);
    if (!internal && actor != house)
        return deny(Denial::NotAuthorized, Rejection::NotAuthorized);
    return Verdict::ok();
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::AdjustFaithShare& c,
                         const CommandContent& content) {
    if (auto result = validate_internal(world, actor, content); !result)
        return result;
    const auto& rules = rules_for(content);
    if (!world.exists(c.province))
        return deny(Denial::BadValue, Rejection::UnknownEntity);
    if (std::ranges::find(rules.faiths, c.faith, &FaithDef::id) == rules.faiths.end())
        return deny(Denial::UnknownFaith, Rejection::InvalidArgument);
    if (text_key(kReasonTexts, c.reason).empty() ||
        !can_adjust_faith_share(world, rules, c.province, c.faith, c.delta_pm))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::AdjustFaithShare& c, const CommandContent& content) {
    PAT_VERIFY(apply_faith_share_adjustment(world, rules_for(content), c.province, c.faith, c.delta_pm));
}

namespace {
std::int32_t clamped_metric(std::int64_t value) {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, 10000));
}

void record(World& world, LogKind kind, std::int32_t next, std::int32_t previous) {
    if (next != previous)
        (void)world.append_religion_log({0, kNoDate, kind, 0, next, previous});
}
}  // namespace

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::SetChurchPolicy& c,
                         const CommandContent& content) {
    if (auto result = validate_internal(world, actor, content); !result)
        return result;
    const auto& rules = rules_for(content);
    const bool automatic = c.reason == static_cast<std::uint16_t>(ReligionReason::Drift);
    if (c.level >= kPolicyLevels ||
        (!automatic && c.reason != static_cast<std::uint16_t>(ReligionReason::Scenario)) ||
        c.lock_months != rules.policy_lock_months ||
        !is_sane_date(date_plus_months(world.today(), c.lock_months)))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    const auto& realm = world.crisis().realm;
    if (automatic &&
        !policy_unlocked(world.religion().church, rules, realm.enabled ? realm.phase : 0, world.today()))
        return deny(Denial::Locked, Rejection::InvalidState);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::SetChurchPolicy& c, const CommandContent&) {
    auto next = world.religion().church;
    const auto previous = next.policy;
    next.policy = static_cast<ChurchPolicy>(c.level);
    next.policy_locked_until = date_plus_months(world.today(), c.lock_months);
    PAT_VERIFY(world.set_church_state(next));
    record(world, LogKind::PolicyChanged, c.level, static_cast<std::int32_t>(previous));
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::AdjustChurchState& c,
                         const CommandContent& content) {
    if (auto result = validate_internal(world, actor, content); !result)
        return result;
    using Change = cmd::AdjustChurchState;
    if (c.kind == Change::kDelta) {
        if (c.field == Change::kCouncilSupport) {
            const auto& church = world.religion().church;
            if (church.council_stage != CouncilStage::Convened)
                return deny(Denial::NoCouncil, Rejection::InvalidState);
            const auto support = static_cast<std::int64_t>(church.council_support_x100) + c.delta_x100;
            if (support < 0 || support > std::numeric_limits<std::int32_t>::max())
                return deny(Denial::BadValue, Rejection::InvalidArgument);
            return Verdict::ok();
        }
        if (c.field < Change::kAuthority || c.field > Change::kVetoHeat)
            return deny(Denial::BadValue, Rejection::InvalidArgument);
        return Verdict::ok();
    }
    if (c.kind != Change::kMonthly || c.ob_avg_pm > 1000 || c.council_pressure_x100 < 0 ||
        c.council_form < static_cast<std::uint8_t>(HeadForm::Patriarch) ||
        c.council_form > static_cast<std::uint8_t>(HeadForm::Synod) ||
        c.agenda < static_cast<std::uint8_t>(ChurchAgenda::RestorePatriarchate) ||
        c.agenda > static_cast<std::uint8_t>(ChurchAgenda::SuppressSchism))
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    const auto& church = world.religion().church;
    const auto chosen = static_cast<ChurchAgenda>(c.agenda);
    const bool permanent = church.head_form != HeadForm::Locum;
    if (permanent && chosen == ChurchAgenda::RestorePatriarchate)
        return deny(Denial::BadValue, Rejection::InvalidArgument);
    if (chosen != church.agenda && !agenda_unlocked(church, rules_for(content), world.today()))
        return deny(Denial::Locked, Rejection::InvalidState);
    return Verdict::ok();
}

void apply_command(World& world, const cmd::AdjustChurchState& c, const CommandContent&) {
    auto next = world.religion().church;
    if (c.kind == cmd::AdjustChurchState::kDelta) {
        if (c.field == cmd::AdjustChurchState::kCouncilSupport) {
            // Support is an accumulated total, independent of the four bounded Church metrics.
            next.council_support_x100 += c.delta_x100;
            PAT_VERIFY(world.set_church_state(next));
            return;
        }
        const std::array fields{
            &next.authority_x100, &next.unity_x100, &next.dependence_x100, &next.veto_heat_x100};
        auto& metric = *fields[c.field - 1];
        const auto previous = metric;
        metric = clamped_metric(static_cast<std::int64_t>(metric) + c.delta_x100);
        PAT_VERIFY(world.set_church_state(next));
        record(world, LogKind::Metric, metric, previous);
        return;
    }
    const auto previous = next.agenda;
    next.authority_x100 = clamped_metric(c.authority_x100);
    next.unity_x100 = clamped_metric(c.unity_x100);
    next.dependence_x100 = clamped_metric(c.dependence_x100);
    next.veto_heat_x100 = clamped_metric(c.veto_heat_x100);
    if (next.head_form == HeadForm::Locum && next.council_stage == CouncilStage::None) {
        next.council_form = static_cast<HeadForm>(c.council_form);
        next.council_pressure_x100 = c.council_pressure_x100;
    }
    next.agenda = static_cast<ChurchAgenda>(c.agenda);
    if (previous != next.agenda)
        next.agenda_since = world.today();
    auto meta = world.religion().meta;
    meta.ob_avg_pm = c.ob_avg_pm;
    PAT_VERIFY(world.set_church_state(next));
    PAT_VERIFY(world.set_religion_meta(meta));
    record(world, LogKind::AgendaChanged, c.agenda, static_cast<std::int32_t>(previous));
}

Verdict validate_command(const World& world,
                         DynastyId actor,
                         const cmd::AdvanceChurchHead& c,
                         const CommandContent& content) {
    if (auto result = validate_internal(world, actor, content); !result)
        return result;
    return validate_council(world, c, rules_for(content));
}

void apply_command(World& world, const cmd::AdvanceChurchHead& c, const CommandContent& content) {
    apply_council(world, c, rules_for(content));
}
}  // namespace pat::sim::religion
