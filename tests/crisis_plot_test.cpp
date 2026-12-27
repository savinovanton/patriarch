#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/replay.hpp"

#include <doctest/doctest.h>

#include <array>
#include <string_view>

#include "crisis_checkpoint.hpp"
#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;

}  // namespace

TEST_CASE("crisis plots: manual creation binds the organizer and the current sovereign") {
    Fixture f;
    const auto young = f.person(kCrown, Date::from_ymd(1698, 1, 1), f.head(kCrown));
    REQUIRE(f.world.set_crisis_claim({young, kCrown, ClaimBasis::Blood, kStart}));
    REQUIRE(f.world.set_crisis_stance({kOrganizer, Stance::Loyalist, 7500, kStart}));
    const auto before = f.world.compute_hash();
    const auto sovereign = f.head(kCrown);
    const auto organizer = f.head(kOrganizer);
    constexpr auto change = PlotKind::ChangeSovereign;
    const auto rejected =
        f.execute({{kOrganizer, cmd::StartPlot{static_cast<PlotKind>(2), f.candidate, sovereign, organizer}},
                   {kAlly, cmd::StartPlot{change, f.candidate, sovereign, organizer}},
                   {kOrganizer, cmd::StartPlot{change, f.candidate, f.head(kAlly), organizer}},
                   {kOrganizer, cmd::StartPlot{change, sovereign, sovereign, organizer}},
                   {kOrganizer, cmd::StartPlot{change, young, sovereign, organizer}}});
    CHECK(rejected.rejected == 5);
    CHECK(f.world.compute_hash() == before);

    // A house can choose to plot even if it is loyal and the realm is in phase zero.
    const auto id = f.start();
    const auto& plot = *f.world.find_crisis_plot(id);
    CHECK(plot.kind == PlotKind::ChangeSovereign);
    CHECK(plot.state == PlotState::Forming);
    CHECK(plot.secrecy_x100 == 6700);
    CHECK(plot.organizer == kOrganizer);
    CHECK(plot.organizer_char == organizer);
    CHECK(plot.candidate == f.candidate);
    CHECK(plot.target == sovereign);
    const auto members = f.world.crisis_plot_members(id);
    REQUIRE(members.size() == 1);
    CHECK(members.front().character == organizer);
    CHECK(members.front().role == PlotRole::Organizer);
    CHECK(f.execute({f.start_order()}).rejected == 1);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis plots: invitations respect willingness and leave the player's decision to the player") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    const auto plot = f.start();
    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Loyalist, 6000, kStart}));
    REQUIRE(f.world.set_crisis_stance({kPlayer, Stance::Plotter, 0, kStart}));

    const auto ally = f.head(kAlly);
    const auto player = f.head(kPlayer);
    const Command invite_ally{kOrganizer, cmd::JoinPlot{plot, kAlly, ally, cmd::JoinPlot::kInvite}};
    const Command invite_player{kOrganizer, cmd::JoinPlot{plot, kPlayer, player, cmd::JoinPlot::kInvite}};
    CHECK(f.execute({invite_ally, invite_player, {kAlly, cmd::JoinPlot{plot, kPlayer, player}}}).rejected ==
          3);
    CHECK(f.world.crisis_plot_members(plot).size() == 1);

    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Plotter, 0, kStart}));
    const Command volunteer{kPlayer, cmd::JoinPlot{plot, kPlayer, player}};
    CHECK(f.execute({volunteer}).rejected == 1);
    auto public_plot = *f.world.find_crisis_plot(plot);
    public_plot.exposure_x100 = 3000;
    REQUIRE(f.world.update_crisis_plot(public_plot));
    REQUIRE(f.execute({invite_ally, volunteer}).applied == 2);
    CHECK(f.world.crisis_plot_of(ally) == plot);
    CHECK(f.world.crisis_plot_of(player) == plot);
    CHECK(f.execute({invite_ally}).rejected == 1);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis plots: outsider commands cannot distinguish hidden plots from missing plots") {
    Fixture f;
    const auto plot = f.start();
    const auto outsider = f.head(kAlly);
    const auto content = f.content();
    const auto missing = validate(f.world, {kAlly, cmd::JoinPlot{plot + 1, kAlly, outsider}}, content);
    REQUIRE_FALSE(missing.has_value());
    REQUIRE(missing.error().reason == Rejection::UnknownEntity);

    const std::array<Command, 3> external{{
        {kAlly, cmd::JoinPlot{plot, kAlly, outsider}},
        {kAlly, cmd::LeavePlot{plot, outsider}},
        {kAlly, cmd::ContributeToPlot{plot, outsider, Contribution::Influence, 1}},
    }};
    for (const auto& order : external) {
        const auto hidden = validate(f.world, order, content);
        REQUIRE_FALSE(hidden.has_value());
        CHECK(hidden.error().reason == missing.error().reason);
        CHECK(hidden.error().code == missing.error().code);
        CHECK(std::string_view(hidden.error().detail) == missing.error().detail);
    }

    const auto forbidden =
        validate(f.world, {{}, cmd::LeavePlot{plot, outsider, cmd::LeavePlot::kDied}}, content);
    REQUIRE_FALSE(forbidden.has_value());
    CHECK(forbidden.error().reason == Rejection::NotAuthorized);
    CHECK(forbidden.error().code == 33);

    auto public_plot = *f.world.find_crisis_plot(plot);
    public_plot.exposure_x100 = 3000;
    REQUIRE(f.world.update_crisis_plot(public_plot));
    for (const auto& order : {external[1], external[2]}) {
        const auto result = validate(f.world, order, content);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().reason == Rejection::NotAuthorized);
    }
}

TEST_CASE("crisis plots: a contribution debits once and members share their house capacity") {
    Fixture f;
    const auto purse = economy::AccountRef::of(kOrganizer);
    REQUIRE(f.world.set_initial_treasury(purse, 5000));
    const auto plot = f.start();
    const auto organizer = f.head(kOrganizer);
    const auto associate = f.person(kOrganizer);
    REQUIRE(f.execute({{kOrganizer, cmd::JoinPlot{plot, kOrganizer, associate}}}).applied == 1);

    const Command two_points{kOrganizer,
                             cmd::ContributeToPlot{plot, organizer, Contribution::Money, 2, 4000}};
    const Command mismatched{kOrganizer,
                             cmd::ContributeToPlot{plot, organizer, Contribution::Money, 1, 4000}};
    const auto payments = f.execute({mismatched, two_points, two_points});
    CHECK(payments.applied == 1);
    CHECK(payments.rejected == 2);
    CHECK(f.world.treasury(purse) == 1000);
    const auto account = f.world.resolve_account(purse);
    REQUIRE(account.has_value());
    CHECK(f.world.economy().accounts.open_line(*account, economy::LedgerCode::GiftsBribes) == -4000);
    CHECK(plot_strength(f.world, plot) == 2);

    const auto shared =
        f.execute({{kOrganizer, cmd::ContributeToPlot{plot, organizer, Contribution::Access, 3}},
                   {kOrganizer, cmd::ContributeToPlot{plot, associate, Contribution::Access, 3}},
                   {kOrganizer, cmd::ContributeToPlot{plot, associate, Contribution::Access, 2}}});
    CHECK(shared.applied == 2);
    CHECK(shared.rejected == 1);
    CHECK(plot_strength(f.world, plot) == 7);

    CHECK(f.execute({{kAlly, cmd::LeavePlot{plot, associate}},
                     {{}, cmd::LeavePlot{plot, associate, cmd::LeavePlot::kDied}}})
              .rejected == 2);
    REQUIRE(f.execute({{kOrganizer, cmd::LeavePlot{plot, associate}}}).applied == 1);
    CHECK(f.world.crisis_plot_of(associate) == 0);
    CHECK(plot_strength(f.world, plot) == 5);
    CHECK(f.world.treasury(purse) == 1000);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis plots: weekly progress and discovery replay from the same external orders") {
    Fixture f;
    f.rules->balance.plot_detect_base = 0;
    f.rules->balance.plot_detect_age = 1000;
    f.rules->balance.plot_detect_age_cap = 1;
    f.rules->balance.plot_detect_cap = 1000;
    const auto associate = f.person(kOrganizer);
    auto live = f.simulation();
    const auto plot = live.world().crisis().realm.next_plot_id;
    ReplayRecorder recorder(kSeed, 413, kStart, 1);
    REQUIRE(live.submit(f.start_order()));
    REQUIRE(live.submit({kOrganizer, cmd::JoinPlot{plot, kOrganizer, associate}}));
    REQUIRE(live.tick().external_commands.applied == 2);
    recorder.after_tick(live);

    auto weekly = kStart + 1;
    while (!is_weekly_slot(plot, weekly)) {
        ++weekly;
    }
    const auto record_through = [&](Date date) {
        while (live.world().today() < date) {
            (void)live.tick();
            recorder.after_tick(live);
        }
    };
    record_through(weekly + 1);
    const auto* prepared = live.world().find_crisis_plot(plot);
    REQUIRE(prepared != nullptr);
    CHECK(prepared->readiness_x100 > 0);
    CHECK(prepared->exposure_x100 > 0);
    CHECK(live.world().crisis().coup_log.empty());

    auto restored = f.simulation();
    pat::test::restore_crisis_checkpoint(live, restored);
    record_through(weekly + 9);
    restored.run_days(live.world().today() - restored.world().today());
    CHECK(restored.world().compute_hash() == live.world().compute_hash());
    CHECK(std::ranges::equal(restored.pending_internal(), live.pending_internal()));
    CHECK(live.world().find_crisis_plot(plot) == nullptr);
    CHECK(live.world().crisis_plot_members(plot).empty());
    const auto& outcomes = live.world().crisis().coup_log;
    REQUIRE(outcomes.size() == 1);
    CHECK(outcomes.front().plot == plot);
    CHECK(outcomes.front().outcome == CoupOutcome::PlotExposed);

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    auto reproduced = f.simulation();
    REQUIRE(play_replay(reproduced, replay.value()).ok);
    CHECK(reproduced.world().compute_hash() == live.world().compute_hash());
    pat::test::require_valid(reproduced.world());
}

TEST_CASE("crisis plots: a death before queued discovery closes the plot without exposure") {
    Fixture f;
    const auto plot = f.start();
    auto simulation = f.simulation();
    const auto phase = f.world.crisis().realm.phase;
    simulation.restore_state(
        f.world,
        {{{}, cmd::Die{f.candidate, CauseOfDeath::Illness}},
         {{}, cmd::AdvancePlot{plot, cmd::AdvancePlot::kDiscovered, 300, 6700, 0, kPlotKnown}}});
    (void)simulation.tick();
    const auto& world = simulation.world();
    CHECK_FALSE(world.is_alive(f.candidate));
    CHECK(world.find_crisis_plot(plot) == nullptr);
    CHECK(world.crisis().realm.phase == phase);
    CHECK(world.crisis().coup_log.empty());
    pat::test::require_valid(world);
}

TEST_CASE("crisis plots: an ineligible candidate releases members on the death tick") {
    Fixture f;
    const auto associate = f.person(kOrganizer);
    auto simulation = f.simulation();
    const auto plot = simulation.world().crisis().realm.next_plot_id;
    REQUIRE(simulation.submit(f.start_order()));
    REQUIRE(simulation.submit({kOrganizer, cmd::JoinPlot{plot, kOrganizer, associate}}));
    REQUIRE(simulation.tick().external_commands.applied == 2);
    REQUIRE(simulation.submit({{}, cmd::Die{f.candidate, CauseOfDeath::Illness}}));
    REQUIRE(simulation.tick().external_commands.applied == 1);
    const auto& world = simulation.world();
    CHECK_FALSE(world.is_alive(f.candidate));
    CHECK(world.find_crisis_plot(plot) == nullptr);
    CHECK(world.crisis_plot_of(f.head(kOrganizer)) == 0);
    CHECK(world.crisis_plot_of(associate) == 0);
    CHECK(world.crisis().coup_log.empty());
    pat::test::require_valid(world);
}
