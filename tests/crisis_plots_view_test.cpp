#include "pat/data/content_source.hpp"
#include "pat/game/crisis_plots.hpp"
#include "pat/game/event_log_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>

#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::test::crisis_plot;

const loc::Localizer& strings() {
    static const data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    static const auto loaded = loc::load_localization(source);
    REQUIRE(loaded.ok());
    return loaded.localizer;
}

void reveal(World& world, PlotId id, bool known = false) {
    auto plot = *world.find_crisis_plot(id);
    plot.exposure_x100 = known ? 0 : sim::kRumourVisibleX100;
    plot.known = known ? kPlotKnown : 0;
    REQUIRE(world.update_crisis_plot(plot));
}

}  // namespace

TEST_CASE("crisis plot views hide secret plots and restrict contributions and detection") {
    Fixture f;
    const auto id = f.start();
    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    const auto empty = pat::game::build_plot_list_view(context);
    CHECK(empty.available);
    CHECK(empty.plots.empty());
    CHECK(empty.empty_title == context.loc.format("ui.crisis.plots.empty.title"));
    CHECK_FALSE(empty.empty_note.empty());
    CHECK_FALSE(pat::game::build_coup_view(context, id).available);

    const auto organizer = f.head(kOrganizer);
    const auto ally = f.head(kAlly);
    REQUIRE(f.world.add_crisis_plot_member({id, ally, kAlly, PlotRole::Member, kStart, {0, 0, 4, 0, 0}}));
    auto row = *f.world.find_crisis_plot_member(id, organizer);
    row.contrib = {8, 0, 0, 0, 0};
    REQUIRE(f.world.update_crisis_plot_member(row));
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 6000, 2, kStart}));

    context.viewer = kAlly;
    const auto member = pat::game::build_plot_list_view(context);
    REQUIRE(member.plots.size() == 1);
    const auto& member_plot = member.plots.front();
    CHECK(member_plot.access == ui::PlotAccess::Member);
    REQUIRE(member_plot.members.size() == 2);
    const auto organizer_row = std::ranges::find(member_plot.members,
                                                 pat::game::family_id(f.world, organizer),
                                                 [](const auto& entry) { return entry.character.id; });
    REQUIRE(organizer_row != member_plot.members.end());
    CHECK_FALSE(organizer_row->contributions.has_value());
    const auto ally_row = std::ranges::find(member_plot.members,
                                            pat::game::family_id(f.world, ally),
                                            [](const auto& entry) { return entry.character.id; });
    REQUIRE(ally_row != member_plot.members.end());
    REQUIRE(ally_row->contributions.has_value());
    CHECK(ally_row->contributions->total == 4);
    CHECK_FALSE(member_plot.detection.has_value());
    CHECK(member_plot.strength == 12);
    CHECK_FALSE(member_plot.execute.has_value());
    CHECK_FALSE(pat::game::build_coup_view(context, id).odds.has_value());

    reveal(f.world, id);
    context.viewer = kPlayer;
    const auto rumour = pat::game::build_plot_list_view(context);
    REQUIRE(rumour.plots.size() == 1);
    CHECK(rumour.plots.front().access == ui::PlotAccess::Rumour);
    REQUIRE(rumour.plots.front().members.size() == 2);
    for (const auto& row_view : rumour.plots.front().members) {
        CHECK_FALSE(row_view.contributions.has_value());
        CHECK(row_view.contribute.empty());
        CHECK_FALSE(row_view.leave.has_value());
    }
    CHECK_FALSE(rumour.plots.front().secrecy_x100.has_value());
    CHECK_FALSE(rumour.plots.front().readiness_x100.has_value());
    CHECK(rumour.plots.front().strength == 12);
    CHECK_FALSE(rumour.plots.front().detection.has_value());
    CHECK_FALSE(rumour.plots.front().execute.has_value());
    CHECK(rumour.plots.front().invitations.empty());
    reveal(f.world, id, true);
    const auto known = pat::game::build_plot_list_view(context);
    REQUIRE(known.plots.size() == 1);
    CHECK(known.plots.front().access == ui::PlotAccess::Known);
    CHECK(known.plots.front().strength == 12);
    REQUIRE(known.plots.front().members.size() == 2);
    CHECK_FALSE(known.plots.front().members.front().contributions.has_value());
    CHECK_FALSE(known.plots.front().secrecy_x100.has_value());

    context.viewer = kOrganizer;
    const auto own = pat::game::build_plot_list_view(context);
    REQUIRE(own.plots.size() == 1);
    CHECK(own.plots.front().access == ui::PlotAccess::Organizer);
    REQUIRE(own.plots.front().strength.has_value());
    CHECK(*own.plots.front().strength == 12);
    REQUIRE(own.plots.front().detection.has_value());
    CHECK(own.plots.front().detection->chance_pm ==
          calculate_plot_week(f.world, *f.world.find_crisis_plot(id), *f.rules).detect_pm);
    CHECK_FALSE(own.plots.front().detection->explanation.terms.empty());

    context.rules.court = nullptr;
    const auto unscored = pat::game::build_plot_list_view(context);
    REQUIRE(unscored.plots.size() == 1);
    for (const auto& invitation : unscored.plots.front().invitations) {
        CHECK_FALSE(invitation.score_x100.has_value());
        CHECK(invitation.explanation.label.empty());
        CHECK(invitation.decision.label.empty());
    }

    context.rules.crisis = nullptr;
    CHECK_FALSE(pat::game::build_plot_list_view(context).available);
    CHECK_FALSE(pat::game::build_coup_view(context, id).available);
}

TEST_CASE("crisis plot views use the player and reject stale organizers, invite choices and quotes") {
    Fixture f;
    pat::test::start_game(f.world, kOrganizer);
    const auto inactive_claimant = f.person(kOrganizer);
    REQUIRE(f.world.set_crisis_claim({inactive_claimant, kOrganizer, ClaimBasis::Force, kStart}));
    REQUIRE(f.world.set_family_status(
        {.character = inactive_claimant, .flags = family::kPersonDisowned, .disowned_on = kStart}));
    pat::game::CrisisContext context{strings(), f.world, kOrganizer, f.content()};
    const auto creation = pat::game::build_plot_list_view(context);
    REQUIRE(creation.can_create);
    CHECK(creation.creation_warning ==
          "Заговор могут раскрыть. Тогда государь заподозрит ваш род и его союзников.");
    CHECK(creation.coup_warning == context.loc.format("ui.crisis.coup.warning.execution"));
    f.rules->balance.consequences_execution_enabled = 0;
    CHECK(pat::game::build_plot_list_view(context).coup_warning ==
          context.loc.format("ui.crisis.coup.warning"));
    f.rules->balance.consequences_execution_enabled = 1;
    REQUIRE_FALSE(creation.create.empty());
    const auto active = std::ranges::find(creation.create,
                                          pat::game::family_id(f.world, f.candidate),
                                          [](const auto& row) { return row.candidate.id; });
    REQUIRE(active != creation.create.end());
    REQUIRE(active->strength_x100.has_value());
    CHECK(*active->strength_x100 ==
          claim_strength(f.world, f.candidate, throne_predecessor(f.world), f.content()).strength_x100);
    const auto unclaimed = std::ranges::find(creation.create,
                                             pat::game::family_id(f.world, f.head(kOrganizer)),
                                             [](const auto& row) { return row.candidate.id; });
    REQUIRE(unclaimed != creation.create.end());
    CHECK_FALSE(unclaimed->strength_x100.has_value());
    const auto inactive = std::ranges::find(creation.create,
                                            pat::game::family_id(f.world, inactive_claimant),
                                            [](const auto& row) { return row.candidate.id; });
    REQUIRE(inactive != creation.create.end());
    CHECK_FALSE(inactive->strength_x100.has_value());
    CHECK_FALSE(inactive->create.enabled);

    const auto request = creation.create.front().create.request;
    CHECK(request.organizer == pat::game::family_id(f.world, f.head(kOrganizer)));
    CHECK(request.expected_sovereign == pat::game::family_id(f.world, f.head(kCrown)));
    const auto start = pat::game::crisis_order(context, request);
    REQUIRE(start.has_value());
    CHECK(start->actor == kOrganizer);
    context.viewer = kAlly;
    CHECK_FALSE(pat::game::crisis_order(context, request).has_value());
    CHECK(pat::game::build_plot_list_view(context).create.empty());
    context.viewer = kOrganizer;

    const auto old_head = f.head(kOrganizer);
    const auto alternate = f.person(kOrganizer);
    REQUIRE(f.world.set_dynasty_head(kOrganizer, alternate));
    CHECK_FALSE(pat::game::crisis_order(context, request).has_value());
    REQUIRE(f.world.set_dynasty_head(kOrganizer, old_head));
    REQUIRE(f.execute({*start}).applied == 1);
    const auto id = f.world.crisis().plots.front().id;

    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Loyalist, 6000, kStart}));
    const auto plots = pat::game::build_plot_list_view(context);
    REQUIRE(plots.plots.size() == 1);
    const auto& invitations = plots.plots.front().invitations;
    const auto invite = std::ranges::find(invitations,
                                          ui::CrisisHouseId(kAlly.value()),
                                          [](const auto& entry) { return entry.character.house; });
    REQUIRE(invite != invitations.end());
    CHECK_FALSE(invite->invite.enabled);
    CHECK(invite->invite.reason_code == 15);
    REQUIRE(invite->score_x100.has_value());
    const sim::cmd::SetStance public_stance{kAlly, Stance::Opportunist, 0};
    CHECK(*invite->score_x100 ==
          invite_score_x100(f.world, *f.world.find_crisis_plot(id), public_stance, *f.rules, *f.court_rules));
    CHECK_FALSE(invite->explanation.terms.empty());
    REQUIRE(invite->explanation.terms.size() == 3);
    for (const auto& factor : invite->explanation.terms) {
        CHECK(factor.label != context.loc.format("crisis.term.id16301"));
        CHECK(factor.label != context.loc.format("crisis.term.id16302"));
    }
    CHECK_FALSE(invite->decision.terms.empty());
    CHECK(invite->decision.terms.size() <= 3);
    CHECK(invite->decision.value == invite->explanation.value);
    CHECK(invite->decision.footer == context.loc.format("ui.plots_window.public_estimate"));

    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Plotter, 0, kStart}));
    const auto public_update = pat::game::build_plot_list_view(context);
    const auto updated_invite = std::ranges::find(public_update.plots.front().invitations,
                                                  ui::CrisisHouseId(kAlly.value()),
                                                  [](const auto& entry) { return entry.character.house; });
    REQUIRE(updated_invite != public_update.plots.front().invitations.end());
    CHECK(updated_invite->score_x100 == invite->score_x100);
    CHECK(updated_invite->decision == invite->decision);
    CHECK(updated_invite->explanation == invite->explanation);
    CHECK(updated_invite->invite.enabled);  // Actual command validation retains the real private stance.
    const auto invitation = pat::game::crisis_order(context, invite->invite.request);
    REQUIRE(invitation.has_value());
    REQUIRE(f.execute({*invitation}).applied == 1);
    CHECK_FALSE(pat::game::crisis_order(context, invite->invite.request).has_value());

    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(kOrganizer), 10000));
    const auto money = static_cast<std::uint8_t>(Contribution::Money);
    const auto character = pat::game::family_id(f.world, old_head);
    const auto quote = pat::game::quote_plot_contribution(context, id, character, money, 2);
    REQUIRE(quote.enabled);
    CHECK(quote.request.cost == contribution_cost(Contribution::Money, 2, f.rules->balance));
    ++f.rules->balance.plot_money_per_point_kop;
    CHECK_FALSE(pat::game::crisis_order(context, quote.request).has_value());
    const auto updated = pat::game::quote_plot_contribution(context, id, character, money, 2);
    REQUIRE(updated.enabled);
    CHECK(updated.request.cost == quote.request.cost + 2);
}

TEST_CASE("crisis plot views keep pending reports with the reporting house") {
    Fixture f;
    const auto id = f.start();
    reveal(f.world, id);
    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    const auto available = pat::game::build_plot_list_view(context);
    REQUIRE(available.plots.size() == 1);
    const auto& report = available.plots.front().denounce;
    REQUIRE(report.has_value());
    CHECK_FALSE(report->confirmed.empty());
    CHECK_FALSE(report->false_report.empty());
    CHECK_FALSE(report->pending.has_value());
    REQUIRE(report->send.has_value());
    const auto order = pat::game::crisis_order(context, report->send->request);
    REQUIRE(order.has_value());
    REQUIRE(f.execute({*order}).applied == 1);

    const auto pending = pat::game::build_plot_list_view(context);
    REQUIRE(pending.pending_reports.size() == 1);
    REQUIRE(pending.pending_reports.front().pending.has_value());
    CHECK(pending.pending_reports.front().pending->days_left ==
          f.rules->balance.suspicion_investigation_days);
    REQUIRE(pending.pending_reports.front().send.has_value());
    CHECK(pending.pending_reports.front().send->reason_code == 24);
    context.viewer = kAlly;
    CHECK(pat::game::build_plot_list_view(context).pending_reports.empty());
}

TEST_CASE("crisis plot verdicts are the reporting player's chronicle notes in newest-first order") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    const auto reporter = f.head(kPlayer);
    const auto accused = f.head(kOrganizer);
    const auto other_accused = f.head(kCrown);
    const auto first_date = f.world.today();
    using Report = cmd::ResolveDenunciation;
    constexpr auto confirmed = kReportNoteBase + Report::kConfirmed;
    constexpr auto false_report = kReportNoteBase + Report::kFalse;
    constexpr auto inconclusive = kReportNoteBase + Report::kInconclusive;
    constexpr auto founded = static_cast<std::int32_t>(sim::CommandType::FoundDynasty);
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, {}, founded));
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, {}, kNoteClaimPressed));
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, accused, confirmed));
    REQUIRE(f.world.record_chronicle_note(kAlly, f.head(kAlly), accused, confirmed));
    (void)f.world.advance_day();
    const auto later_date = f.world.today();
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, {}, inconclusive));
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, accused, kNotePlotClosed));
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, accused, kNoteCoupSucceeded));
    REQUIRE(f.world.record_chronicle_note(kPlayer, reporter, other_accused, false_report));
    REQUIRE(f.world.set_dynasty_head(kOrganizer, f.person(kOrganizer)));

    pat::game::CrisisContext context{strings(), f.world, kPlayer, f.content()};
    const auto view = pat::game::build_plot_list_view(context);
    REQUIRE(view.verdicts.size() == 3);
    const auto accused_name = pat::game::character_display_name(f.world, accused);
    const auto other_name = pat::game::character_display_name(f.world, other_accused);
    const auto unknown = context.loc.format("chronicle.unknown_person");
    CHECK(view.verdicts[0].title == context.loc.format("ui.crisis.verdict.false"));
    CHECK(view.verdicts[0].description == context.loc.format("ui.crisis.verdict.false.description"));
    CHECK(view.verdicts[0].date == pat::game::format_date(context.loc, later_date));
    CHECK(view.verdicts[0].accused == other_name);
    CHECK(view.verdicts[1].title == context.loc.format("ui.crisis.verdict.inconclusive"));
    CHECK(view.verdicts[1].description == context.loc.format("ui.crisis.verdict.inconclusive.description"));
    CHECK(view.verdicts[1].accused == unknown);
    CHECK(view.verdicts[2].title == context.loc.format("ui.crisis.verdict.confirmed"));
    CHECK(view.verdicts[2].description == context.loc.format("ui.crisis.verdict.confirmed.description"));
    CHECK(view.verdicts[2].date == pat::game::format_date(context.loc, first_date));
    CHECK(view.verdicts[2].accused == accused_name);
    CHECK(view.pending_reports.empty());

    const auto chronicle = pat::game::build_chronicle(context.loc, f.world, kPlayer);
    const auto reporter_name = pat::game::character_display_name(f.world, reporter);
    const auto check_note = [&](std::int32_t param, const char* key, const std::string& who) {
        const auto row =
            std::ranges::find_if(chronicle, [&](const auto& item) { return item.entry.param == param; });
        REQUIRE(row != chronicle.end());
        CHECK(row->text == context.loc.format(key, {loc::Arg("a", reporter_name), loc::Arg("b", who)}));
    };
    check_note(founded, "chronicle.game.founded", unknown);
    check_note(kNoteClaimPressed, "chronicle.claim.pressed", unknown);
    check_note(kNotePlotClosed, "chronicle.plot.closed", accused_name);
    check_note(kNoteCoupSucceeded, "chronicle.coup.success", accused_name);
    check_note(confirmed, "chronicle.report.confirmed", accused_name);
    check_note(false_report, "chronicle.report.false", other_name);
    check_note(inconclusive, "chronicle.report.inconclusive", unknown);

    context.viewer = kAlly;
    CHECK(pat::game::build_plot_list_view(context).verdicts.empty());
    context.viewer = {};
    const auto public_view = pat::game::build_plot_list_view(context);
    CHECK(public_view.available);
    CHECK(public_view.verdicts.empty());
}

TEST_CASE("crisis coup views use exact snapshot odds, order status and visible recorded outcomes") {
    Fixture f;
    const auto id = f.start();
    pat::game::CrisisContext context{strings(), f.world, kOrganizer, f.content()};
    auto view = pat::game::build_coup_view(context, id);
    REQUIRE(view.execute.has_value());
    CHECK(view.execute->reason_code == 19);
    auto plot = *f.world.find_crisis_plot(id);
    plot.state = PlotState::Ready;
    plot.readiness_x100 = kMaxPointsX100;
    REQUIRE(f.world.update_crisis_plot(plot));
    view = pat::game::build_coup_view(context, id);
    REQUIRE(view.execute.has_value());
    CHECK(view.execute->reason_code == 20);
    CHECK_FALSE(view.window.open);

    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    realm.phase_since = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    context.capital = "Москва";
    const auto hash = f.world.compute_hash();
    view = pat::game::build_coup_view(context, id);
    REQUIRE(view.odds.has_value());
    const auto odds = preview_coup(f.world, plot, f.content());
    CHECK(view.window.open);
    CHECK(view.capital == context.capital);
    CHECK(view.odds->outcomes[0].chance_pm == odds.p_success);
    CHECK(view.odds->outcomes[1].chance_pm == odds.p_partial);
    CHECK(view.odds->outcomes[2].chance_pm == kPermille - odds.p_success - odds.p_partial);
    CHECK(view.odds->coup_power_x100 == odds.coup_power_x100);
    CHECK(view.odds->resist_power_x100 == odds.resist_power_x100);
    CHECK(view.odds->guard_control_x100 == realm.guard_control_x100);
    CHECK_FALSE(view.odds->chance.terms.empty());
    CHECK_FALSE(view.odds->power.terms.empty());
    CHECK(view.warning == pat::game::build_plot_list_view(context).coup_warning);
    const auto original_power = view.odds->power;
    CHECK(f.world.compute_hash() == hash);
    REQUIRE(view.execute.has_value());
    REQUIRE(view.execute->enabled);
    const auto request = view.execute->request;
    const auto execute = pat::game::crisis_order(context, request);
    REQUIRE(execute.has_value());
    REQUIRE(f.execute({*execute}).applied == 1);
    view = pat::game::build_coup_view(context, id);
    CHECK(view.pending);
    CHECK_FALSE(view.pending_note.empty());
    REQUIRE(view.execute.has_value());
    CHECK(view.execute->reason_code == 21);
    CHECK_FALSE(pat::game::crisis_order(context, request).has_value());

    const auto seq = f.world.append_crisis_coup_log({.plot = id,
                                                     .date = kStart,
                                                     .organizer = kOrganizer,
                                                     .candidate = f.candidate,
                                                     .target = f.head(kCrown),
                                                     .outcome = CoupOutcome::Success,
                                                     .roll = 17,
                                                     .p_success = odds.p_success,
                                                     .p_partial = odds.p_partial,
                                                     .terms = odds.terms});
    REQUIRE(seq.has_value());
    REQUIRE(f.world.remove_crisis_plot(id));
    auto later = f.world.crisis().realm;
    later.guard_control_x100 = 9500;
    later.authority_x100 = 9200;
    REQUIRE(f.world.set_crisis_realm(later));

    const auto failed_id = f.start();
    const auto new_odds = preview_coup(f.world, *f.world.find_crisis_plot(failed_id), f.content());
    CHECK(new_odds.terms != odds.terms);
    REQUIRE(f.world.remove_crisis_plot(failed_id));
    REQUIRE(f.world.append_crisis_coup_log({.plot = failed_id,
                                            .date = f.world.today(),
                                            .organizer = kOrganizer,
                                            .candidate = f.candidate,
                                            .target = f.head(kCrown),
                                            .outcome = CoupOutcome::Failed,
                                            .severity = 1,
                                            .roll = 999,
                                            .p_success = new_odds.p_success,
                                            .p_partial = new_odds.p_partial,
                                            .terms = new_odds.terms}));

    const auto result = pat::game::build_coup_view(context, id);
    REQUIRE(result.result.has_value());
    CHECK(result.result->sequence == *seq);
    REQUIRE(result.result->recorded_roll.has_value());
    const auto& roll = *result.result->recorded_roll;
    CHECK(roll.roll == 17);
    CHECK(roll.success_pm == odds.p_success);
    CHECK(roll.partial_pm == odds.p_partial);
    CHECK(roll.terms_x100 == odds.terms);
    CHECK(roll.coup_power_x100 == odds.coup_power_x100);
    CHECK(roll.resist_power_x100 == odds.resist_power_x100);
    CHECK(roll.power == original_power);
    const auto private_list = pat::game::build_plot_list_view(context);
    REQUIRE(private_list.outcomes.size() == 2);
    CHECK(private_list.outcomes[0].plot == id);
    REQUIRE(private_list.outcomes[0].recorded_roll.has_value());
    CHECK(private_list.outcomes[0].recorded_roll->power == original_power);
    CHECK(private_list.outcomes[1].plot == failed_id);
    REQUIRE(private_list.outcomes[1].recorded_roll.has_value());
    CHECK(private_list.outcomes[1].recorded_roll->severity == 1);

    context.viewer = kPlayer;
    const auto public_result = pat::game::build_coup_view(context, id);
    REQUIRE(public_result.result.has_value());
    CHECK_FALSE(public_result.result->recorded_roll.has_value());
    CHECK_FALSE(public_result.result->organizer.valid());
    CHECK_FALSE(pat::game::build_coup_view(context, failed_id).available);
    const auto public_list = pat::game::build_plot_list_view(context);
    REQUIRE(public_list.outcomes.size() == 1);
    CHECK(public_list.outcomes.front().plot == id);
    CHECK_FALSE(public_list.outcomes.front().recorded_roll.has_value());
    CHECK_FALSE(public_list.outcomes.front().organizer.valid());
}
