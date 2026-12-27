#include "pat/data/content_source.hpp"
#include "pat/game/crisis_plots.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/visibility.hpp"

#include <algorithm>
#include <filesystem>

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

    context.rules.crisis = nullptr;
    CHECK_FALSE(pat::game::build_plot_list_view(context).available);
    CHECK_FALSE(pat::game::build_coup_view(context, id).available);
}

TEST_CASE("crisis plot views use the player and reject stale organizers, invite choices and quotes") {
    Fixture f;
    pat::test::start_game(f.world, kOrganizer);
    pat::game::CrisisContext context{strings(), f.world, kOrganizer, f.content()};
    const auto creation = pat::game::build_plot_list_view(context);
    REQUIRE(creation.can_create);
    REQUIRE_FALSE(creation.create.empty());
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
    CHECK(*invite->score_x100 ==
          invite_score_x100(f.world, *f.world.find_crisis_plot(id), kAlly, *f.rules, *f.court_rules));
    CHECK_FALSE(invite->explanation.terms.empty());

    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Plotter, 0, kStart}));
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
                                                     .p_success = odds.p_success,
                                                     .p_partial = odds.p_partial,
                                                     .terms = odds.terms});
    REQUIRE(seq.has_value());
    REQUIRE(f.world.remove_crisis_plot(id));
    const auto result = pat::game::build_coup_view(context, id);
    REQUIRE(result.result.has_value());
    CHECK(result.result->sequence == *seq);
    REQUIRE(result.result->recorded_roll.has_value());
    CHECK(result.result->recorded_roll->terms_x100 == odds.terms);
    context.viewer = kPlayer;
    const auto public_result = pat::game::build_coup_view(context, id);
    REQUIRE(public_result.result.has_value());
    CHECK_FALSE(public_result.result->recorded_roll.has_value());
    CHECK_FALSE(public_result.result->organizer.valid());
}
