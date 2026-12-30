#include "pat/game/crisis_plots.hpp"

#include "pat/game/campaign_labels.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/guard.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <numeric>
#include <string_view>
#include <utility>

#include "crisis_report_text.hpp"

namespace pat::game {
namespace {

using sim::crisis::CoupLogEntry;
using sim::crisis::CoupOutcome;
using sim::crisis::Plot;
using sim::crisis::PlotId;
using sim::crisis::PlotRole;
using sim::crisis::PlotState;
using ui::CrisisAction;

constexpr std::array<std::string_view, sim::crisis::kContributionKinds> kContributionLabels{
    "ui.crisis.plots.contribution.money",
    "ui.crisis.plots.contribution.forces",
    "ui.crisis.plots.contribution.influence",
    "ui.crisis.plots.contribution.access",
    "ui.crisis.plots.contribution.information",
};

ui::PlotWindowView window_view(const CrisisContext& context) {
    const bool open = sim::crisis::coup_window_open(context.world.crisis().realm);
    return {open, context.loc.format(open ? "ui.crisis.plots.window.open" : "ui.crisis.plots.window.closed")};
}

std::pair<ui::PlotStage, std::string_view> plot_stage(PlotState state) {
    switch (state) {
        case PlotState::Ready:
            return {ui::PlotStage::Ready, "ui.crisis.plots.ready"};
        case PlotState::Executing:
            return {ui::PlotStage::Executing, "ui.crisis.plots.executing"};
        case PlotState::Forming:
            return {ui::PlotStage::Forming, "ui.crisis.plots.forming"};
    }
    return {};
}

ui::CrisisControl execute_control(const CrisisContext& context, PlotId plot) {
    return crisis_control(context, {.action = CrisisAction::ExecuteCoup, .plot = plot});
}

std::pair<ui::CoupOutcome, std::string_view> outcome_text(CoupOutcome outcome) {
    switch (outcome) {
        case CoupOutcome::Success:
            return {ui::CoupOutcome::Success, "ui.crisis.coup.success"};
        case CoupOutcome::Partial:
            return {ui::CoupOutcome::Partial, "ui.crisis.coup.partial"};
        case CoupOutcome::Failed:
            return {ui::CoupOutcome::Failed, "ui.crisis.coup.failed"};
        case CoupOutcome::PlotExposed:
            return {ui::CoupOutcome::Exposed, "ui.crisis.coup.exposed"};
    }
    return {};
}

std::optional<ui::CoupResultView> outcome_view(const CrisisContext& context, const CoupLogEntry& entry) {
    const bool own = entry.organizer == context.viewer;
    // The ring retains the organizer, but no longer has the membership or rumour of a retired plot.
    // The transfer of the throne is public. The organizer's receipt carries the private calculation.
    if (!own && entry.outcome != CoupOutcome::Success) {
        return {};
    }
    const auto [outcome, key] = outcome_text(entry.outcome);
    ui::CoupResultView result{
        .plot = entry.plot,
        .sequence = entry.seq,
        .outcome = outcome,
        .title = context.loc.format(key),
        .date = format_date(context.loc, entry.date),
        .candidate = crisis_person(context, entry.candidate),
        .organizer = own ? ui::CrisisHouseId(entry.organizer.value()) : ui::CrisisHouseId{},
        .recorded_roll = {},
    };
    if (own && entry.outcome != CoupOutcome::PlotExposed) {
        auto& roll = result.recorded_roll.emplace();
        roll.severity = entry.severity;
        roll.roll = entry.roll;
        roll.success_pm = entry.p_success;
        roll.partial_pm = entry.p_partial;
        roll.terms_x100 = entry.terms;
        // Never re-estimate a resolved coup using today's guard or the new sovereign.
        const auto historical = sim::crisis::coup_from_terms(entry.terms, *context.rules.crisis);
        sim::economy::Breakdown power;
        sim::crisis::explain_coup_power(historical, power);
        roll.power = crisis_explanation(context.loc, power);
        roll.coup_power_x100 = historical.coup_power_x100;
        roll.resist_power_x100 = historical.resist_power_x100;
    }
    return result;
}

ui::DenounceView denounce_view(const CrisisContext& context,
                               PlotId plot,
                               sim::DynastyId accused,
                               bool member,
                               const sim::crisis::Denunciation* pending) {
    ui::DenounceView view;
    view.plot = plot;
    view.accused = ui::CrisisHouseId(accused.value());
    view.accused_name = crisis_house(context, accused);
    view.confirmed = context.loc.format("ui.crisis.plots.report.confirmed");
    view.false_report = context.loc.format("ui.crisis.plots.report.false");
    if (member) {
        view.participation_warning = context.loc.format("ui.crisis.plots.report.member");
    }
    if (pending) {
        view.pending = ui::DenunciationPending{
            pending->id,
            context.loc.format("ui.crisis.plots.report.pending"),
            std::max(0, pending->resolve_on - context.world.today()),
        };
    }
    if (crisis_player_active(context)) {
        view.send =
            crisis_control(context, {.action = CrisisAction::Denounce, .house = view.accused, .plot = plot});
    }
    return view;
}

ui::PlotMemberView member_view(const CrisisContext& context,
                               const sim::crisis::PlotMember& member,
                               bool organizer,
                               bool can_issue_orders) {
    ui::PlotMemberView result;
    result.character = crisis_person(context, member.character);
    result.role = context.loc.format(member.role == PlotRole::Organizer ? "ui.crisis.plots.organizer"
                                                                        : "ui.crisis.plots.member");
    const bool own = member.dynasty == context.viewer;
    if (own || organizer) {
        result.contributions = ui::PlotContributionView{
            member.contrib, std::accumulate(member.contrib.begin(), member.contrib.end(), 0)};
    }
    if (own && can_issue_orders) {
        const auto id = result.character.id;
        result.leave =
            crisis_control(context, {.action = CrisisAction::LeavePlot, .person = id, .plot = member.plot});
        for (std::size_t slot = 0; slot < kContributionLabels.size(); ++slot) {
            result.contribute.push_back({
                context.loc.format(kContributionLabels[slot]),
                quote_plot_contribution(context, member.plot, id, static_cast<std::uint8_t>(slot), 1),
            });
        }
    }
    return result;
}

ui::JoinPlotPreview invitation_view(const CrisisContext& context, const Plot& plot, sim::DynastyId house) {
    ui::JoinPlotPreview result;
    result.character = crisis_person(context, sim::family_acting_head(context.world, house));
    result.invite = crisis_control(context,
                                   {.action = CrisisAction::Invite,
                                    .person = result.character.id,
                                    .house = ui::CrisisHouseId(house.value()),
                                    .plot = plot.id});
    if (context.rules.court) {
        sim::economy::Breakdown explanation;
        const bool own = sim::owns_information(context.viewer, house);
        if (own) {
            result.score_x100 = sim::crisis::invite_score_x100(
                context.world, plot, house, *context.rules.crisis, *context.rules.court, &explanation);
        } else {
            // Stance and exact loyalty belong to the other house. Reuse the calculation with its
            // neutral projection; the command still validates against the authoritative state.
            const sim::cmd::SetStance public_stance{house, sim::crisis::Stance::Opportunist, 0};
            result.score_x100 = sim::crisis::invite_score_x100(context.world,
                                                               plot,
                                                               public_stance,
                                                               *context.rules.crisis,
                                                               *context.rules.court,
                                                               &explanation);
            sim::economy::Breakdown public_terms;
            public_terms.begin(explanation.root().code, explanation.root().unit, explanation.total());
            for (std::size_t i = 1; i < explanation.size(); ++i) {
                const auto& node = explanation.node(static_cast<sim::economy::NodeIndex>(i));
                if (node.code != 16301 && node.code != 16302)
                    (void)public_terms.add_term(sim::economy::kRootNode, node.code, node.value);
            }
            explanation = public_terms;
        }
        result.explanation = crisis_explanation(context.loc, explanation);
        result.decision = crisis_decision_explanation(context.loc, explanation);
        if (!own) {
            const auto note = context.loc.format("ui.plots_window.public_estimate");
            result.explanation.footer = note;
            result.decision.footer = note;
        }
    }
    return result;
}

ui::PlotView plot_view(const CrisisContext& context, const Plot& plot, bool can_issue_orders) {
    const auto& world = context.world;
    const auto members = world.crisis_plot_members(plot.id);
    const bool organizer = plot.organizer == context.viewer;
    const bool member = organizer || std::ranges::any_of(members, [&](const auto& entry) {
                            return entry.dynasty == context.viewer;
                        });
    ui::PlotView view;
    view.id = plot.id;
    view.access =
        (plot.known & sim::crisis::kPlotKnown) != 0 ? ui::PlotAccess::Known : ui::PlotAccess::Rumour;
    if (member) {
        view.access = organizer ? ui::PlotAccess::Organizer : ui::PlotAccess::Member;
        view.secrecy_x100 = plot.secrecy_x100;
        view.readiness_x100 = plot.readiness_x100;
    }
    // A public rumour reveals the roster and its aggregate power, but no individual pledges.
    for (const auto& entry : members) {
        view.members.push_back(member_view(context, entry, organizer, can_issue_orders));
    }
    view.kind = context.loc.format("ui.crisis.plots.change_sovereign");
    const auto [stage, stage_key] = plot_stage(plot.state);
    view.state = stage;
    view.state_label = context.loc.format(stage_key);
    view.candidate = crisis_person(context, plot.candidate);
    view.organizer = crisis_person(context, plot.organizer_char);
    view.window = window_view(context);
    view.strength = sim::crisis::plot_strength(world, plot.id);
    if (organizer) {
        sim::economy::Breakdown explanation;
        const auto week = sim::crisis::calculate_plot_week(world, plot, *context.rules.crisis, &explanation);
        view.detection = ui::PlotDetectionRisk{week.detect_pm, crisis_explanation(context.loc, explanation)};
    }
    if (can_issue_orders) {
        for (const auto id : world.members_of(context.viewer)) {
            if (world.crisis_plot_of(id) != plot.id) {
                auto person = crisis_person(context, id);
                auto join = crisis_control(
                    context, {.action = CrisisAction::JoinPlot, .person = person.id, .plot = plot.id});
                view.join.emplace_back(std::move(person), std::move(join));
            }
        }
        const auto& reports = world.crisis().denunciations;
        const auto pending = std::ranges::find_if(reports, [&](const auto& report) {
            return report.plot == plot.id && report.denouncer == context.viewer &&
                   report.accused == plot.organizer;
        });
        view.denounce = denounce_view(
            context, plot.id, plot.organizer, member, pending != reports.end() ? &*pending : nullptr);
        if (organizer) {
            view.execute = execute_control(context, plot.id);
            for (std::size_t i = 0; i < world.dynasties().size(); ++i) {
                const auto house = sim::DynastyId(static_cast<std::uint32_t>(i));
                if (house != context.viewer && !world.dynasty_extinct(house)) {
                    view.invitations.push_back(invitation_view(context, plot, house));
                }
            }
        }
    }
    return view;
}

std::string coup_warning(const CrisisContext& context) {
    const auto& balance = context.rules.crisis->balance;
    const bool execution_risk =
        balance.consequences_execution_enabled && balance.consequences_hard_execution_pm > 0;
    return context.loc.format(execution_risk ? "ui.crisis.coup.warning.execution" : "ui.crisis.coup.warning");
}

void add_creation_options(const CrisisContext& context, ui::PlotListView& view) {
    view.creation_warning = context.loc.format("ui.crisis.plots.creation_warning");
    view.coup_warning = coup_warning(context);
    const auto& world = context.world;
    const auto organizer = family_id(world, sim::family_acting_head(world, context.viewer));
    const auto sovereign = family_id(world, world.crisis().realm.emperor);
    const auto predecessor = sim::crisis::throne_predecessor(world);
    const auto add_candidate = [&](sim::CharacterId id) {
        auto candidate = crisis_person(context, id);
        auto create = crisis_control(context,
                                     {.action = CrisisAction::StartPlot,
                                      .person = candidate.id,
                                      .expected_sovereign = sovereign,
                                      .organizer = organizer});
        view.can_create |= create.enabled;
        std::optional<std::int32_t> strength;
        if (const auto* claim = world.find_crisis_claim(id);
            claim && sim::crisis::active_claim(world, *claim))
            strength = sim::crisis::claim_strength(world, id, predecessor, context.rules).strength_x100;
        view.create.push_back({std::move(candidate), std::move(create), strength});
    };
    for (const auto& claim : world.crisis().claims) {
        add_candidate(claim.claimant);
    }
    for (const auto id : world.members_of(context.viewer)) {
        if (!world.find_crisis_claim(id) && id != world.crisis().realm.emperor) {
            add_candidate(id);
        }
    }
    if (view.create.empty()) {
        view.create_reason = context.loc.format("ui.crisis.plots.create.no_candidates");
    }
}

void add_verdicts(const CrisisContext& context, ui::PlotListView& view) {
    for (const auto& entry : context.world.chronicle(context.viewer)) {
        if (entry.kind != sim::ChronicleKind::Note)
            continue;
        const auto* text = detail::report_text(entry.param);
        if (!text)
            continue;
        auto name = character_display_name(
            context.loc, context.world, entry.b, context.names.names, context.names.campaign);
        if (name.empty())
            name = context.loc.format("chronicle.unknown_person");
        view.verdicts.push_back({format_date(context.loc, entry.date),
                                 std::move(name),
                                 context.loc.format(text->title),
                                 context.loc.format(text->description)});
    }
    std::ranges::reverse(view.verdicts);
}

ui::CoupOddsView odds_view(const CrisisContext& context, const Plot& plot) {
    ui::CoupOddsView view;
    sim::economy::Breakdown power, chance, guard;
    const auto odds = sim::crisis::preview_coup(context.world, plot, context.rules, &power, &chance);
    const auto& realm = context.world.crisis().realm;
    view.coup_power_x100 = odds.coup_power_x100;
    view.resist_power_x100 = odds.resist_power_x100;
    view.guard_control_x100 = realm.guard_control_x100;
    view.power = crisis_explanation(context.loc, power);
    view.chance = crisis_explanation(context.loc, chance);
    if (!context.rules.court ||
        sim::crisis::calculate_guard_control(context.world,
                                             *context.rules.court,
                                             *context.rules.crisis,
                                             realm.guard_shift_x100,
                                             &guard,
                                             context.rules.army) != realm.guard_control_x100) {
        // The odds use the last published guard control even before the next control update.
        guard.begin(16410, sim::economy::Unit::Hundredths, realm.guard_control_x100);
    }
    view.guard_control = crisis_explanation(context.loc, guard);
    view.outcomes = {{
        {ui::CoupOutcome::Success,
         odds.p_success,
         context.loc.format("ui.crisis.coup.success"),
         context.loc.format("ui.crisis.coup.consequences.success")},
        {ui::CoupOutcome::Partial,
         odds.p_partial,
         context.loc.format("ui.crisis.coup.partial"),
         context.loc.format("ui.crisis.coup.consequences.partial")},
        {ui::CoupOutcome::Failed,
         static_cast<std::uint16_t>(sim::crisis::kPermille - odds.p_success - odds.p_partial),
         context.loc.format("ui.crisis.coup.failed"),
         context.loc.format("ui.crisis.coup.consequences.failed")},
    }};
    return view;
}

}  // namespace

ui::CrisisControl quote_plot_contribution(const CrisisContext& context,
                                          std::uint32_t plot,
                                          ui::FamilyId character,
                                          std::uint8_t kind,
                                          std::int16_t points) {
    const auto cost = context.rules.crisis
                          ? sim::crisis::contribution_cost(static_cast<sim::crisis::Contribution>(kind),
                                                           points,
                                                           context.rules.crisis->balance)
                          : 0;
    return crisis_control(context,
                          {.action = CrisisAction::Contribute,
                           .person = character,
                           .plot = plot,
                           .kind = kind,
                           .points = points,
                           .cost = cost});
}

ui::PlotListView build_plot_list_view(const CrisisContext& context) {
    ui::PlotListView view;
    if (!crisis_available(context)) {
        return view;
    }
    view.available = true;
    const auto& world = context.world;
    const bool can_issue_orders = crisis_player_active(context);
    for (const auto& plot : world.crisis().plots) {
        if (sim::plot_visible(world, context.viewer, plot.id)) {
            view.plots.push_back(plot_view(context, plot, can_issue_orders));
        }
    }
    if (view.plots.empty()) {
        view.empty_title = context.loc.format("ui.crisis.plots.empty.title");
        view.empty_note = context.loc.format("ui.crisis.plots.empty.note");
    }
    if (can_issue_orders) {
        add_creation_options(context, view);
        add_verdicts(context, view);
    }
    for (const auto& report : world.crisis().denunciations) {
        if (report.denouncer == context.viewer) {
            const bool member =
                std::ranges::any_of(world.crisis_plot_members(report.plot),
                                    [&](const auto& entry) { return entry.dynasty == context.viewer; });
            view.pending_reports.push_back(
                denounce_view(context, report.plot, report.accused, member, &report));
        }
    }
    for (const auto& entry : world.crisis().coup_log) {
        if (auto outcome = outcome_view(context, entry)) {
            view.outcomes.push_back(std::move(*outcome));
        }
    }
    return view;
}

ui::CoupView build_coup_view(const CrisisContext& context, std::uint32_t id) {
    ui::CoupView view;
    if (!crisis_available(context)) {
        return view;
    }
    const auto& world = context.world;
    if (!sim::plot_visible(world, context.viewer, id)) {
        const auto& log = world.crisis().coup_log;
        const auto entry = std::ranges::find(log, id, &CoupLogEntry::plot);
        if (entry != log.end()) {
            view.result = outcome_view(context, *entry);
            if (view.result) {
                view.available = true;
                view.plot = id;
                view.candidate = view.result->candidate;
            }
        }
        return view;
    }

    const auto& plot = *world.find_crisis_plot(id);
    view.available = true;
    view.plot = id;
    view.candidate = crisis_person(context, plot.candidate);
    view.capital = context.capital;
    view.window = window_view(context);
    view.pending = plot.state == PlotState::Executing;
    if (view.pending) {
        view.pending_note = context.loc.format("ui.crisis.coup.pending");
    }
    if (plot.organizer == context.viewer) {
        view.odds = odds_view(context, plot);
        view.odds_note = context.loc.format("ui.crisis.coup.odds_note");
        view.warning = coup_warning(context);
        if (crisis_player_active(context)) {
            view.execute = execute_control(context, id);
        }
    }
    return view;
}

}  // namespace pat::game
