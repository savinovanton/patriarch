#include "pat/core/assert.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace pat::sim::crisis {
namespace {

using Verdict = core::Result<void, CommandError>;
using Resolve = cmd::ResolveDenunciation;
using Advance = cmd::AdvancePlot;
using events::Scope;
using events::ScopeKind;

constexpr Scope kRealmScope = Scope::make(ScopeKind::Realm, 0);

// Group keys are independent of the installed story pack. Reconciliation retains them on load.
events::EventKey filing_key() {
    static const auto key = events::event_key("crisis.denounce") | events::kCooldownGroupBit;
    return key;
}

events::EventKey rumour_key(PlotId id) {
    static const auto base = events::event_key("crisis.rumour") | events::kCooldownGroupBit;
    return base ^ id;
}

events::Cooldown filing_cooldown(const World& world, DynastyId actor, const CrisisBalance& balance) {
    return {Scope::make(ScopeKind::Dynasty, actor.value()),
            filing_key(),
            world.today() + balance.suspicion_denounce_cooldown_days};
}

Denunciation
complaint(const World& world, DynastyId actor, const cmd::Denounce& command, const CrisisBalance& balance) {
    return {0,
            actor,
            command.accused,
            command.plot,
            world.today(),
            world.today() + balance.suspicion_investigation_days};
}

bool closed_house(const World& world, DynastyId house) {
    return !world.exists(house) || world.dynasty_extinct(house);
}

bool case_lapsed(const World& world, const Denunciation& row) {
    return closed_house(world, row.denouncer) || closed_house(world, row.accused) ||
           row.accused == world.crisis().realm.throne_house;
}

Advance reveal(PlotId id) {
    return {id, Advance::kDiscovered, 0, 0, 0, kPlotKnown};
}

void adjust(std::vector<Command>& effects, DynastyId house, std::int32_t points, SuspicionReason reason) {
    if (points != 0)
        effects.push_back(change_suspicion(house, points * 100, reason));
}

void exposed_houses(const World& world,
                    const Plot& plot,
                    const Disclosure& report,
                    const CrisisBalance& balance,
                    std::vector<Command>& effects) {
    std::array<DynastyId, kMaxMembersPerPlot + 1> charged{};
    std::size_t count = 0;
    const auto charge = [&](DynastyId house) {
        if (closed_house(world, house) ||
            (report.plot == plot.id && (house == report.accused || house == report.informer)))
            return;
        const auto seen = std::span{charged}.first(count);
        if (std::ranges::find(seen, house) != seen.end())
            return;
        charged[count++] = house;
        if (house == plot.organizer)
            adjust(effects, house, balance.suspicion_expose_organizer, SuspicionReason::Organizer);
        else
            adjust(effects, house, balance.suspicion_expose_member, SuspicionReason::Member);
    };
    charge(plot.organizer);
    for (const auto& member : world.crisis_plot_members(plot.id))
        charge(member.dynasty);
}

}  // namespace

Verdict validate_report(const World& world,
                        DynastyId actor,
                        const cmd::Denounce& command,
                        const CommandContent& content) {
    if (!world.crisis().realm.enabled || !content.crisis)
        return Verdict::err({Rejection::InvalidState, "the throne crisis is disabled", 1});
    if (closed_house(world, actor))
        return Verdict::err({Rejection::NotAuthorized, "only a living house can file a report"});
    if (actor == command.accused)
        return Verdict::err({Rejection::InvalidArgument, "cannot denounce your own house", 23});
    if (closed_house(world, command.accused) || command.accused == world.crisis().realm.throne_house)
        return Verdict::err({Rejection::InvalidArgument, "the accused is not an eligible house", 26});
    if (command.plot != 0 && !plot_visible(world, actor, command.plot))
        return Verdict::err({Rejection::UnknownEntity, "unknown plot", 2});
    const auto& balance = content.crisis->balance;
    const auto row = complaint(world, actor, command, balance);
    for (const auto& pending : world.crisis().denunciations)
        if (pending.denouncer == actor && pending.accused == command.accused)
            return Verdict::err({Rejection::InvalidState, "this report is already pending", 24});
    const auto cooldown = filing_cooldown(world, actor, balance);
    if (world.event_on_cooldown(cooldown.scope, cooldown.key))
        return Verdict::err({Rejection::InvalidState,
                             "this house recently filed a report",
                             25,
                             world.find_event_cooldown(cooldown.scope, cooldown.key)->until});
    if (balance.suspicion_denounce_cooldown_days > 0 &&
        (!is_sane_date(cooldown.until) || (world.event_state().cooldowns.size() >= events::kMaxCooldowns &&
                                           !world.find_event_cooldown(cooldown.scope, cooldown.key))))
        return Verdict::err({Rejection::InvalidState, "cannot retain the filing deadline"});
    if (!world.can_add_crisis_denunciation(row))
        return Verdict::err({Rejection::InvalidState, "cannot open another investigation"});
    return Verdict::ok();
}

void file_report(World& world, DynastyId actor, const cmd::Denounce& command, const CrisisBalance& balance) {
    PAT_VERIFY(world.add_crisis_denunciation(complaint(world, actor, command, balance)).has_value());
    if (balance.suspicion_denounce_cooldown_days > 0)
        PAT_VERIFY(world.set_event_cooldown(filing_cooldown(world, actor, balance)));
}

bool investigation_due(const World& world, const Denunciation& row) {
    return row.resolve_on <= world.today() || case_lapsed(world, row);
}

Resolve resolve_report(const World& world,
                       const Denunciation& row,
                       const CommandContent& content,
                       std::uint16_t roll) {
    if (case_lapsed(world, row))
        return {row.id, Resolve::kInconclusive, roll, 0, 0};
    const auto chance = denunciation_chance(world, *content.crisis, row);
    auto verdict = denunciation_verdict(chance, roll);
    // Death, an invalid succession or a previous order can make exposure impossible on this very day.
    // Never grant a reward for an exposure that the command processor would reject.
    if (verdict == Resolve::kConfirmed && !validate_plot_command(world, {}, reveal(chance.plot), content))
        verdict = Resolve::kInconclusive;
    return {row.id, verdict, roll, chance.p_confirm, static_cast<std::uint8_t>(chance.truth)};
}

Verdict
validate_report(const World& world, DynastyId actor, const Resolve& command, const CommandContent& content) {
    if (actor.valid())
        return Verdict::err({Rejection::NotAuthorized, "only the system may close a report", 33});
    if (!content.crisis || !world.crisis().realm.enabled)
        return Verdict::err({Rejection::InvalidState, "the throne crisis is disabled", 1});
    const auto* row = world.find_crisis_denunciation(command.id);
    if (!row || !investigation_due(world, *row))
        return Verdict::err({Rejection::InvalidState, "no investigation is due"});
    if (command.roll >= 1000 || resolve_report(world, *row, content, command.roll) != command)
        return Verdict::err({Rejection::InvalidArgument, "inconsistent investigation verdict"});
    return Verdict::ok();
}

void close_report(World& world, const Resolve& command) {
    const auto row = *world.find_crisis_denunciation(command.id);
    const auto& heads = world.dynasties().head;
    PAT_VERIFY(world.remove_crisis_denunciation(row.id));
    if (!closed_house(world, row.denouncer))
        PAT_VERIFY(world.record_chronicle_note(
            row.denouncer, heads[row.denouncer.index()], heads[row.accused.index()], 4400 + command.verdict));
}

Disclosure investigation_effects(const World& world,
                                 const Command& command,
                                 const CommandContent& content,
                                 const Disclosure& parent,
                                 std::vector<Command>& effects) {
    if (!content.crisis)
        return {};
    const auto& balance = content.crisis->balance;
    if (const auto* claim = std::get_if<cmd::PressClaim>(&command.payload)) {
        if (open_claim(world))
            adjust(effects,
                   world.characters().dynasty[claim->claimant.index()],
                   balance.suspicion_open_claim,
                   SuspicionReason::Claim);
    } else if (const auto* update = std::get_if<Advance>(&command.payload)) {
        if (update->step == Advance::kDiscovered)
            exposed_houses(world, *world.find_crisis_plot(update->plot), parent, balance, effects);
    } else if (const auto* result = std::get_if<Resolve>(&command.payload)) {
        const auto& row = *world.find_crisis_denunciation(result->id);
        const auto actor = row.denouncer;
        if (result->verdict == Resolve::kConfirmed) {
            const auto chance = denunciation_chance(world, *content.crisis, row);
            effects.push_back({{}, reveal(chance.plot)});
            adjust(effects, row.accused, balance.suspicion_confirmed_accused, SuspicionReason::Accused);
            adjust(effects, actor, balance.suspicion_confirmed_informer, SuspicionReason::Informer);
            if (balance.suspicion_informer_honor != 0)
                effects.push_back(
                    {{}, cmd::AdjustHonorWithReason{actor, balance.suspicion_informer_honor, 402}});
            if (content.court && balance.suspicion_informer_favor_x100 != 0)
                effects.push_back(
                    {{}, cmd::AdjustFavor{actor, balance.suspicion_informer_favor_x100, 0, 402, 0}});
            return {chance.plot, row.accused, actor};
        }
        if (result->verdict == Resolve::kFalse) {
            if (balance.suspicion_false_honor != 0)
                effects.push_back(
                    {{}, cmd::AdjustHonorWithReason{actor, balance.suspicion_false_honor, 401}});
            adjust(effects, actor, balance.suspicion_false_informer, SuspicionReason::FalseReport);
            const auto from = world.dynasties().head[row.accused.index()];
            const auto to = world.dynasties().head[actor.index()];
            if (balance.suspicion_false_opinion != 0 && world.is_alive(from) && world.is_alive(to))
                effects.push_back(
                    {{},
                     cmd::AdjustOpinion{
                         from, to, core::Fixed32::from_int(balance.suspicion_false_opinion), 402}});
        }
    }
    return {};
}

bool can_publish_rumour(const World& world,
                        const Plot& plot,
                        std::int32_t exposure_x100,
                        const CrisisBalance& balance) {
    if (plot.exposure_x100 >= kRumourVisibleX100 || exposure_x100 < kRumourVisibleX100 ||
        balance.stance_loyalist_denounce_delay_months == 0)
        return true;
    return is_sane_date(date_plus_months(world.today(), balance.stance_loyalist_denounce_delay_months)) &&
           (world.event_state().cooldowns.size() < events::kMaxCooldowns ||
            world.find_event_cooldown(kRealmScope, rumour_key(plot.id)));
}

void update_rumour(World& world, const Plot& previous, const Plot& next, const CrisisBalance& balance) {
    if (next.exposure_x100 < kRumourVisibleX100) {
        if (previous.exposure_x100 >= kRumourVisibleX100)
            clear_rumour(world, next.id);
        return;
    }
    if (previous.exposure_x100 >= kRumourVisibleX100 || balance.stance_loyalist_denounce_delay_months == 0)
        return;
    const auto until = date_plus_months(world.today(), balance.stance_loyalist_denounce_delay_months);
    PAT_VERIFY(world.set_event_cooldown({kRealmScope, rumour_key(next.id), until}));
}

void clear_rumour(World& world, PlotId plot) {
    (void)world.clear_event_cooldown(kRealmScope, rumour_key(plot));
}

bool rumour_due(const World& world, const Plot& plot) {
    return plot.exposure_x100 >= kRumourVisibleX100 &&
           !world.event_on_cooldown(kRealmScope, rumour_key(plot.id));
}

}  // namespace pat::sim::crisis
