#include "pat/core/assert.hpp"
#include "pat/sim/court/parties.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <variant>

namespace pat::sim::crisis {

namespace {
using Transition = std::optional<cmd::SetCrisisPhase>;

cmd::SetCrisisPhase step(const Realm& realm, std::uint8_t target, PhaseReason reason) {
    return {target, realm.phase, static_cast<std::uint16_t>(reason)};
}

PhaseSignals collect(const World& world, const CommandContent& content) {
    const auto& state = world.crisis();
    const auto& rules = *content.crisis;
    PhaseSignals signals;
    for (const auto& plot : state.plots) {
        signals.largest_plot = std::max(signals.largest_plot, world.crisis_plot_members(plot.id).size());
    }
    for (const auto& row : state.suspicion) {
        signals.max_suspicion_x100 = std::max(signals.max_suspicion_x100, row.value_x100);
    }
    RealmAggregates court_inputs;
    collect_court_inputs(world, rules, content.court, court_inputs);
    signals.opposition_share_pm = court_inputs.politics.opposition_share_pm;
    const auto calculation = calculate_stability(state.realm, rules, court_inputs);
    signals.court_input_x100 = calculation.input_x100[static_cast<std::size_t>(Component::Court)];
    return signals;
}

bool cooling_due(const World& world) {
    const auto& realm = world.crisis().realm;
    return realm.last_calc != kNoDate && realm.last_calc + 1 == world.today() &&
           realm.phase_since != world.today();
}
}  // namespace

WindowConditions
window_conditions(const Realm& realm, std::int32_t court_input_x100, const CrisisBalance& balance) {
    return {realm.stability_x100 < balance.phases_p3_enter * 100,
            realm.illness == Illness::Grave,
            !realm.emperor.valid(),
            (realm.flags & kRealmSovereignAway) != 0,
            court_input_x100 <= balance.phases_p3_split_court * 100};
}

Transition
next_phase(const Realm& realm, const PhaseSignals& signals, const CrisisBalance& b, bool allow_cooling) {
    const auto current = realm.phase;
    if (!realm.enabled || current > kCoupWindowPhase)
        return {};
    const auto raise = [&](std::uint8_t target, PhaseReason reason) -> Transition {
        if (target > current)
            return step(realm, target, reason);
        return {};
    };
    const auto window = window_conditions(realm, signals.court_input_x100, b);
    if (window.vacancy)
        return raise(3, PhaseReason::Vacancy);
    if (window.illness)
        return raise(3, PhaseReason::Illness);
    if (window.away)
        return raise(3, PhaseReason::Event);
    if (window.stability || window.division)
        return raise(3, PhaseReason::Stability);

    if (current == 3) {
        if (allow_cooling && realm.stability_x100 >= b.phases_p3_exit * 100)
            return step(realm, 2, PhaseReason::Stability);
        return {};
    }
    if (signals.largest_plot >= static_cast<std::size_t>(b.phases_p2_members))
        return raise(2, PhaseReason::Plot);
    if (signals.max_suspicion_x100 >= b.phases_p2_susp_enter * 100)
        return raise(2, PhaseReason::Suspicion);
    if (current == 2) {
        if (allow_cooling && signals.largest_plot == 0 &&
            signals.max_suspicion_x100 < b.phases_p2_susp_exit * 100)
            return step(realm, 1, PhaseReason::Stability);
        return {};
    }
    if (realm.stability_x100 < b.phases_p1_enter * 100 || signals.opposition_share_pm > 0)
        return raise(1, PhaseReason::Stability);
    if (current == 1 && allow_cooling && realm.stability_x100 >= b.phases_p1_exit * 100)
        return step(realm, 0, PhaseReason::Stability);
    return {};
}

Transition phase_response(const World& world, const Command& order, const CommandContent& content) {
    const auto& realm = world.crisis().realm;
    if (!realm.enabled || !content.crisis)
        return {};
    const auto& b = content.crisis->balance;
    if (const auto* state = std::get_if<cmd::SetRealmState>(&order.payload)) {
        if (state->kind == cmd::SetRealmState::kMonthly)
            return next_phase(realm, collect(world, content), b, cooling_due(world));
        if (state->kind == cmd::SetRealmState::kIllness && realm.illness == Illness::Grave && realm.phase < 3)
            return step(realm, 3, PhaseReason::Illness);
        return {};
    }
    if (const auto* input = std::get_if<cmd::SetRealmInput>(&order.payload);
        input && input->slot == 5 && (input->value & kRealmSovereignAway) && realm.phase < 3)
        return step(realm, 3, PhaseReason::Event);
    if (realm.phase >= 2)
        return {};
    if (const auto* change = std::get_if<cmd::AdjustSuspicion>(&order.payload);
        change && change->delta_x100 > 0 &&
        world.crisis_suspicion_x100(change->dynasty) >= b.phases_p2_susp_enter * 100)
        return step(realm, 2, PhaseReason::Suspicion);
    if (std::holds_alternative<cmd::StartPlot>(order.payload) ||
        std::holds_alternative<cmd::JoinPlot>(order.payload)) {
        const auto enough = [&](const Plot& plot) {
            return world.crisis_plot_members(plot.id).size() >= static_cast<std::size_t>(b.phases_p2_members);
        };
        if (std::ranges::any_of(world.crisis().plots, enough))
            return step(realm, 2, PhaseReason::Plot);
    }
    return {};
}

core::Result<void, CommandError> validate_phase(const World& world,
                                                DynastyId actor,
                                                const cmd::SetCrisisPhase& order,
                                                const CommandContent& content) {
    using Result = core::Result<void, CommandError>;
    const auto& realm = world.crisis().realm;
    if (actor.valid())
        return Result::err({Rejection::NotAuthorized, "only the crisis system can change phase"});
    if (!content.crisis || !realm.enabled || order.previous != realm.phase)
        return Result::err({Rejection::InvalidState, "no matching crisis phase"});
    if (order.phase > kCoupWindowPhase || order.phase == order.previous ||
        order.reason < static_cast<std::uint16_t>(PhaseReason::Stability) ||
        order.reason > static_cast<std::uint16_t>(PhaseReason::Event) ||
        (!realm.emperor.valid() && order.phase != kCoupWindowPhase))
        return Result::err({Rejection::InvalidArgument, "invalid crisis phase transition"});
    if (order.phase < order.previous &&
        (!cooling_due(world) ||
         next_phase(realm, collect(world, content), content.crisis->balance, true) != order))
        return Result::err({Rejection::InvalidState, "crisis has not cooled"});
    return Result::ok();
}

void set_phase(Realm& realm, std::uint8_t phase, Date today) {
    if (phase != realm.phase) {
        realm.phase_since = today;
        realm.phase = phase;
        realm.max_phase = std::max(realm.max_phase, phase);
    }
}

std::string_view phase_text_key(std::uint8_t phase) {
    static constexpr std::array<std::string_view, kPhaseCount> keys{"chronicle.crisis.calm",
                                                                    "chronicle.crisis.unrest",
                                                                    "chronicle.crisis.plots",
                                                                    "chronicle.crisis.window"};
    return phase < keys.size() ? keys[phase] : std::string_view{};
}

void record_phase_change(World& world, std::uint8_t previous) {
    const auto& realm = world.crisis().realm;
    if (realm.phase == previous)
        return;
    const auto recipient = game::player_dynasty(world);
    const auto house = recipient.valid() ? recipient : realm.throne_house;
    if (world.exists(house))
        PAT_VERIFY(world.record_chronicle_note(house, realm.emperor, {}, kPhaseNoteBase + realm.phase));
    if (realm.phase > previous && recipient.valid()) {
        events::JournalEntry warning;
        warning.date = world.today();
        warning.recipient = recipient;
        warning.kind = events::JournalKind::Notify;
        warning.urgency = static_cast<std::uint8_t>(events::Urgency::Critical);
        warning.key = events::event_key(phase_text_key(realm.phase));
        warning.a = previous;
        warning.param = realm.phase;
        (void)world.append_event_journal(warning);
    }
}

void apply_phase(World& world, const cmd::SetCrisisPhase& order) {
    auto realm = world.crisis().realm;
    set_phase(realm, order.phase, world.today());
    PAT_VERIFY(world.set_crisis_realm(realm));
    record_phase_change(world, order.previous);
}

}  // namespace pat::sim::crisis
