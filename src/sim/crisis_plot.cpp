#include "pat/core/assert.hpp"
#include "pat/sim/army/guard_source.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/coup_math.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>

#include "sorted_rows.hpp"

namespace pat::sim::crisis {
namespace {

using Verdict = core::Result<void, CommandError>;
using Advance = cmd::AdvancePlot;
using Leave = cmd::LeavePlot;
using Posting = economy::LedgerCode;
using Account = economy::AccountRef;

enum class PlotDenial : std::uint16_t {
    CrisisOff = 1,
    UnknownPlot = 2,
    NotMember = 4,
    NotOrganizer = 5,
    PlotKindDisabled = 6,
    PlotTableFull = 7,
    PlotMembersFull = 8,
    AlreadyOrganizer = 9,
    AlreadyInPlot = 10,
    MemberIneligible = 11,
    CandidateIneligible = 12,
    CandidateIsTarget = 13,
    TargetInvalid = 14,
    InviteeRefuses = 15,
    InviteeIsPlayer = 16,
    PointsInvalid = 17,
    PlotNotForming = 18,
    PlotNotReady = 19,
    WindowClosed = 20,
    DecisionAlreadyTaken = 21,
    CoupPending = 22,
    NotSystem = 33,
    CannotAfford = 43,
};

Verdict reject(Rejection why, const char* message, PlotDenial code = {}) {
    return Verdict::err({why, message, static_cast<std::uint16_t>(code)});
}

bool enabled(const World& world, const CommandContent& content) {
    return content.crisis && world.crisis().realm.enabled;
}

Verdict disabled() {
    return reject(Rejection::InvalidState, "the throne crisis is disabled", PlotDenial::CrisisOff);
}

Verdict missing_plot() {
    return reject(Rejection::UnknownEntity, "unknown plot", PlotDenial::UnknownPlot);
}

Verdict not_forming() {
    return reject(Rejection::InvalidState, "the plot is no longer forming", PlotDenial::PlotNotForming);
}

Verdict not_member() {
    return reject(Rejection::NotAuthorized, "the actor does not control this member", PlotDenial::NotMember);
}

bool adult(const World& world, CharacterId id, const CommandContent& content) {
    return age_years(world.characters().birth_date[id.index()], world.today()) >=
           succession_or_default(content.succession).adult_age;
}

bool member_eligible(const World& world, CharacterId id, DynastyId house, const CommandContent& content) {
    return eligible_claimant(world, id) && world.characters().dynasty[id.index()] == house &&
           adult(world, id, content);
}

bool candidate_eligible(const World& world, CharacterId id, const CommandContent& content) {
    return world.is_alive(id) &&
           succession_candidate_eligible(world,
                                         succession_or_default(content.succession),
                                         world.characters().dynasty[id.index()],
                                         world.crisis().realm.emperor,
                                         id) &&
           adult(world, id, content);
}

bool current_target(const World& world, CharacterId target) {
    const auto& realm = world.crisis().realm;
    return target == realm.emperor &&
           (target.valid() ? world.is_alive(target) : realm.interregnum_since != kNoDate);
}

bool outcome_available(const World& world, PlotId plot) {
    const auto& state = world.crisis();
    return state.realm.next_log_seq != detail::kMaxCounter &&
           std::ranges::find(state.coup_log, plot, &CoupLogEntry::plot) == state.coup_log.end();
}

bool viable(const World& world, const Plot& plot, const CommandContent& content) {
    return current_target(world, plot.target) &&
           member_eligible(world, plot.organizer_char, plot.organizer, content) &&
           candidate_eligible(world, plot.candidate, content);
}

void retire(World& world, const Plot& plot, std::int32_t note) {
    PAT_VERIFY(world.record_chronicle_note(plot.organizer, plot.organizer_char, plot.candidate, note));
    clear_rumour(world, plot.id);
    PAT_VERIFY(world.remove_crisis_plot(plot.id));
}

}  // namespace

Verdict validate_plot_source(const World& world, const Command& command, CommandSource source) {
    const auto* leave = std::get_if<Leave>(&command.payload);
    if (source == CommandSource::External || command.actor.valid()) {
        if (std::holds_alternative<Advance>(command.payload) ||
            std::holds_alternative<cmd::ResolveCoup>(command.payload) ||
            (leave && leave->reason >= Leave::kDied && leave->reason <= Leave::kClosed))
            return reject(Rejection::NotAuthorized, "this plot update is system only", PlotDenial::NotSystem);
    }
    // A private invitation is resolved by the organizer or by an internal event. Public orders
    // must not identify a hidden plot, even indirectly through different rejection codes.
    if (source == CommandSource::External && world.crisis().realm.enabled) {
        const PlotId* plot = nullptr;
        if (const auto* join = std::get_if<cmd::JoinPlot>(&command.payload)) {
            plot = &join->plot;
        } else if (leave) {
            plot = &leave->plot;
        } else if (const auto* pledge = std::get_if<cmd::ContributeToPlot>(&command.payload)) {
            plot = &pledge->plot;
        } else if (const auto* coup = std::get_if<cmd::ExecuteCoup>(&command.payload)) {
            plot = &coup->plot;
        }
        if (plot && !plot_visible(world, command.actor, *plot))
            return missing_plot();
    }
    return Verdict::ok();
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const cmd::StartPlot& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    if (command.kind != PlotKind::ChangeSovereign)
        return reject(Rejection::InvalidState, "this kind of plot is disabled", PlotDenial::PlotKindDisabled);
    const auto& state = world.crisis();
    if (!current_target(world, command.target))
        return reject(Rejection::InvalidArgument,
                      "the target must be the reigning sovereign or empty during an interregnum",
                      PlotDenial::TargetInvalid);
    if (command.candidate == command.target)
        return reject(
            Rejection::InvalidArgument, "the candidate already reigns", PlotDenial::CandidateIsTarget);
    if (!candidate_eligible(world, command.candidate, content))
        return reject(
            Rejection::InvalidArgument, "the candidate is ineligible", PlotDenial::CandidateIneligible);
    if (!member_eligible(world, command.organizer_char, actor, content))
        return reject(Rejection::InvalidState,
                      "the organizer must be an eligible member of the acting house",
                      PlotDenial::MemberIneligible);
    if (std::ranges::find(state.plots, actor, &Plot::organizer) != state.plots.end())
        return reject(
            Rejection::InvalidState, "the house already leads a plot", PlotDenial::AlreadyOrganizer);
    if (world.crisis_plot_of(command.organizer_char))
        return reject(
            Rejection::InvalidState, "the organizer is already in a plot", PlotDenial::AlreadyInPlot);
    if (state.plots.size() >= kMaxPlots || state.members.size() >= kMaxPlotMembers ||
        state.realm.next_plot_id == detail::kMaxCounter)
        return reject(Rejection::InvalidState, "no plot slot available", PlotDenial::PlotTableFull);
    return Verdict::ok();
}

void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::StartPlot& command,
                        const CommandContent& content) {
    Plot row;
    row.kind = command.kind;
    row.organizer = actor;
    row.organizer_char = command.organizer_char;
    row.candidate = command.candidate;
    row.target = command.target;
    row.created = world.today();
    row.secrecy_x100 = content.crisis->balance.plot_initial_secrecy_x100;
    PAT_VERIFY(world.add_crisis_plot(row).has_value());
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const cmd::JoinPlot& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    if (command.flags & ~cmd::JoinPlot::kInvite)
        return reject(Rejection::InvalidArgument, "unknown invitation flags");
    const bool invited = (command.flags & cmd::JoinPlot::kInvite) != 0;
    if (invited && actor != plot->organizer)
        return reject(Rejection::NotAuthorized, "only the organizer may invite", PlotDenial::NotOrganizer);
    if (!invited && command.house != actor)
        return not_member();
    if (invited && game::is_player(world, command.house))
        return reject(Rejection::InvalidState, "the player must decide", PlotDenial::InviteeIsPlayer);
    if (plot->state != PlotState::Forming || !viable(world, *plot, content))
        return not_forming();
    if (!member_eligible(world, command.character, command.house, content))
        return reject(Rejection::InvalidState, "the member is ineligible", PlotDenial::MemberIneligible);
    if (world.crisis_plot_of(command.character))
        return reject(Rejection::InvalidState, "the member is already in a plot", PlotDenial::AlreadyInPlot);
    const auto& balance = content.crisis->balance;
    if (world.crisis_plot_members(plot->id).size() >= static_cast<std::size_t>(balance.plot_max_members) ||
        world.crisis().members.size() >= kMaxPlotMembers)
        return reject(Rejection::InvalidState, "no member slot available", PlotDenial::PlotMembersFull);
    if (invited &&
        (!content.court || invite_score_x100(world, *plot, command.house, *content.crisis, *content.court) <
                               balance.plot_accept_threshold * 100))
        return reject(Rejection::InvalidState, "the house refuses to join", PlotDenial::InviteeRefuses);
    return Verdict::ok();
}

void apply_plot_command(World& world, DynastyId, const cmd::JoinPlot& command, const CommandContent&) {
    PlotMember member;
    member.plot = command.plot;
    member.dynasty = command.house;
    member.character = command.character;
    member.joined = world.today();
    PAT_VERIFY(world.add_crisis_plot_member(member));
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const Leave& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    const auto* member = world.find_crisis_plot_member(command.plot, command.character);
    if (!member)
        return not_member();
    if (command.reason == Leave::kVoluntary) {
        if (actor != member->dynasty)
            return not_member();
        if (plot->state == PlotState::Executing)
            return reject(Rejection::InvalidState, "the coup is being resolved", PlotDenial::CoupPending);
        return Verdict::ok();
    }
    if (actor.valid())
        return reject(Rejection::NotAuthorized, "only the system may expel a member", PlotDenial::NotSystem);
    switch (command.reason) {
        case Leave::kDied:
            if (!world.is_alive(command.character))
                return Verdict::ok();
            break;
        case Leave::kIneligible:
            if (!member_eligible(world, command.character, member->dynasty, content))
                return Verdict::ok();
            break;
        case Leave::kClosed:
            if (!viable(world, *plot, content))
                return Verdict::ok();
            break;
        default:
            return reject(Rejection::InvalidArgument, "unknown reason for leaving the plot");
    }
    return reject(Rejection::InvalidState, "the requested departure is not due");
}

void apply_plot_command(World& world, DynastyId, const Leave& command, const CommandContent&) {
    const auto& plot = *world.find_crisis_plot(command.plot);
    if (plot.organizer_char == command.character) {
        retire(world, plot, kNotePlotClosed);
    } else {
        PAT_VERIFY(world.remove_crisis_plot_member(command.plot, command.character));
    }
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const cmd::ContributeToPlot& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    const auto* member = world.find_crisis_plot_member(command.plot, command.character);
    if (!member || actor != member->dynasty)
        return not_member();
    if (plot->state != PlotState::Forming || !viable(world, *plot, content))
        return not_forming();
    if (!member_eligible(world, member->character, actor, content))
        return reject(Rejection::InvalidState, "the member is ineligible", PlotDenial::MemberIneligible);
    const auto slot = static_cast<std::size_t>(command.kind);
    const auto points = command.points;
    if (slot >= kContributionKinds || points <= 0 ||
        points > std::numeric_limits<std::int16_t>::max() - member->contrib[slot])
        return reject(Rejection::InvalidArgument, "invalid contribution points", PlotDenial::PointsInvalid);

    if (command.kind == Contribution::Money) {
        const auto cost = command.money_kop;
        if (cost != contribution_cost(command.kind, points, content.crisis->balance) ||
            cost > economy::kMaxPostingKop)
            return reject(Rejection::InvalidArgument,
                          "the money must match the contribution exactly",
                          PlotDenial::PointsInvalid);
        if (!world.economy_present() || world.treasury(Account::of(actor)) < cost ||
            world.preview_money_posting(Account::of(actor), Posting::GiftsBribes, -cost) != -cost)
            return reject(
                Rejection::InvalidState, "insufficient funds for the plot", PlotDenial::CannotAfford);
    } else if (command.money_kop != 0 || !content.court ||
               points > plot_capacity(world, actor, command.kind, *content.crisis, *content.court)) {
        return reject(
            Rejection::InvalidArgument, "invalid or excessive contribution", PlotDenial::PointsInvalid);
    }
    return Verdict::ok();
}

void apply_plot_command(World& world,
                        DynastyId actor,
                        const cmd::ContributeToPlot& command,
                        const CommandContent&) {
    auto member = *world.find_crisis_plot_member(command.plot, command.character);
    if (command.kind == Contribution::Money) {
        PAT_VERIFY(world.post_money(Account::of(actor), Posting::GiftsBribes, -command.money_kop) ==
                   -command.money_kop);
    }
    auto& value = member.contrib[static_cast<std::size_t>(command.kind)];
    value = static_cast<std::int16_t>(value + command.points);
    PAT_VERIFY(world.update_crisis_plot_member(member));
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const Advance& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    if (actor.valid())
        return reject(Rejection::NotAuthorized, "only the system may update a plot", PlotDenial::NotSystem);
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    if (command.step < Advance::kWeekly || command.step > Advance::kReady ||
        (command.known & ~kPlotKnownMask) != 0 || command.readiness_x100 < 0 ||
        command.readiness_x100 > kMaxPointsX100 || command.secrecy_x100 < 0 ||
        command.secrecy_x100 > kMaxPointsX100 || command.exposure_x100 < 0 ||
        command.exposure_x100 > kMaxPointsX100)
        return reject(Rejection::InvalidArgument, "invalid plot update");
    if (command.step == Advance::kVoid)
        return Verdict::ok();
    if (plot->state == PlotState::Executing || !viable(world, *plot, content))
        return not_forming();
    if (command.step == Advance::kDiscovered) {
        if (command.known != kPlotKnown || !outcome_available(world, plot->id))
            return reject(Rejection::InvalidState, "the exposure cannot be recorded");
    } else if (command.readiness_x100 < plot->readiness_x100 ||
               (command.step == Advance::kReady && command.readiness_x100 != kMaxPointsX100) ||
               (command.known & plot->known) != plot->known) {
        return reject(Rejection::InvalidState, "inconsistent weekly plot update");
    } else if (!can_publish_rumour(world, *plot, command.exposure_x100, content.crisis->balance)) {
        return reject(Rejection::InvalidState, "cannot track the first public rumour");
    }
    return Verdict::ok();
}

void apply_plot_command(World& world, DynastyId, const Advance& command, const CommandContent& content) {
    const auto& previous = *world.find_crisis_plot(command.plot);
    auto plot = previous;
    if (command.step == Advance::kVoid) {
        retire(world, plot, kNotePlotClosed);
        return;
    }
    if (command.step == Advance::kDiscovered) {
        CoupLogEntry result;
        result.plot = plot.id;
        result.date = world.today();
        result.organizer = plot.organizer;
        result.candidate = plot.candidate;
        result.target = plot.target;
        result.outcome = CoupOutcome::PlotExposed;
        PAT_VERIFY(world.append_crisis_coup_log(result).has_value());
        auto realm = world.crisis().realm;
        if (realm.phase < 2) {
            realm.phase = 2;
            realm.max_phase = std::max(realm.max_phase, realm.phase);
            realm.phase_since = world.today();
            PAT_VERIFY(world.set_crisis_realm(realm));
        }
        retire(world, plot, kNotePlotExposed);
        return;
    }
    plot.readiness_x100 = command.readiness_x100;
    plot.secrecy_x100 = command.secrecy_x100;
    plot.exposure_x100 = command.exposure_x100;
    plot.known = command.known;
    if (plot.readiness_x100 == kMaxPointsX100)
        plot.state = PlotState::Ready;
    update_rumour(world, previous, plot, content.crisis->balance);
    PAT_VERIFY(world.update_crisis_plot(plot));
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const cmd::ExecuteCoup& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    if (actor != plot->organizer)
        return reject(
            Rejection::NotAuthorized, "only the organizer may launch a coup", PlotDenial::NotOrganizer);
    if (plot->state == PlotState::Executing)
        return reject(
            Rejection::InvalidState, "the coup was already ordered", PlotDenial::DecisionAlreadyTaken);
    if (plot->state != PlotState::Ready)
        return reject(Rejection::InvalidState, "the plot is not yet ready", PlotDenial::PlotNotReady);
    const auto& realm = world.crisis().realm;
    if (!coup_window_open(realm))
        return reject(Rejection::InvalidState, "the coup window is closed", PlotDenial::WindowClosed);
    if (plot->kind != PlotKind::ChangeSovereign)
        return reject(Rejection::InvalidState, "this kind of plot is disabled", PlotDenial::PlotKindDisabled);
    if (!viable(world, *plot, content))
        return reject(Rejection::InvalidState,
                      "the plot no longer has a valid target and participants",
                      PlotDenial::CandidateIneligible);
    if (!outcome_available(world, plot->id))
        return reject(Rejection::InvalidState, "the outcome cannot be recorded");
    return Verdict::ok();
}

void apply_plot_command(World& world, DynastyId, const cmd::ExecuteCoup& command, const CommandContent&) {
    auto plot = *world.find_crisis_plot(command.plot);
    plot.state = PlotState::Executing;
    plot.decision = world.today();
    PAT_VERIFY(world.update_crisis_plot(plot));
}

Verdict validate_plot_command(const World& world,
                              DynastyId actor,
                              const cmd::ResolveCoup& command,
                              const CommandContent& content) {
    if (!enabled(world, content))
        return disabled();
    if (actor.valid())
        return reject(Rejection::NotAuthorized, "the resolution is system only", PlotDenial::NotSystem);
    const auto* plot = world.find_crisis_plot(command.plot);
    if (!plot)
        return missing_plot();
    if (plot->state != PlotState::Executing || plot->decision >= world.today() ||
        !outcome_available(world, plot->id) || !viable(world, *plot, content))
        return reject(Rejection::InvalidState, "this coup cannot be resolved");
    if (command.roll >= kPermille || !std::ranges::all_of(command.terms, [](std::int32_t term) {
            return term >= 0 && term <= kMaxPointsX100;
        }))
        return reject(Rejection::InvalidArgument, "invalid coup draw or contribution");
    // Other orders can change the realm at this boundary. Use the terms captured at the decision,
    // just as when a pending resolution is restored from a save.
    const auto odds = coup_from_terms(command.terms, *content.crisis);
    const auto draw = roll_coup(odds, *content.crisis, command.roll);
    if (command.p_success != odds.p_success || command.p_partial != odds.p_partial ||
        command.outcome != draw.outcome || command.severity != draw.severity)
        return reject(Rejection::InvalidArgument, "the coup result does not match the recorded draw");
    return Verdict::ok();
}

void apply_plot_command(World& world,
                        DynastyId,
                        const cmd::ResolveCoup& command,
                        const CommandContent& content) {
    const auto plot = *world.find_crisis_plot(command.plot);
    CoupLogEntry result;
    result.plot = plot.id;
    result.date = world.today();
    result.organizer = plot.organizer;
    result.candidate = plot.candidate;
    result.target = plot.target;
    result.outcome = command.outcome;
    result.severity = command.severity;
    result.roll = command.roll;
    result.p_success = command.p_success;
    result.p_partial = command.p_partial;
    result.terms = command.terms;
    PAT_VERIFY(world.append_crisis_coup_log(result).has_value());
    if (world.army_enabled() &&
        (command.outcome == CoupOutcome::Success || command.outcome == CoupOutcome::Partial))
        army::handover_guard(world, army::rules_or_defaults(content.army));
    const auto note = command.outcome == CoupOutcome::Success   ? kNoteCoupSucceeded
                      : command.outcome == CoupOutcome::Partial ? kNoteCoupPartial
                                                                : kNoteCoupFailed;
    retire(world, plot, note);
}

std::vector<Command> due_plot_departures(const World& world, const CommandContent& content) {
    std::vector<Command> result;
    for (const auto& plot : world.crisis().plots) {
        if (!viable(world, plot, content)) {
            result.push_back({{}, Advance{plot.id, Advance::kVoid}});
            continue;
        }
        for (const auto& member : world.crisis_plot_members(plot.id)) {
            if (!member_eligible(world, member.character, member.dynasty, content)) {
                const auto reason = world.is_alive(member.character) ? Leave::kIneligible : Leave::kDied;
                result.push_back({{}, Leave{plot.id, member.character, reason}});
            }
        }
    }
    return result;
}

}  // namespace pat::sim::crisis
