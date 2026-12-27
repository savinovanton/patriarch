// SAVE-A1 and SAVE-A7. The dynasty.v1 companion in dynasty_acceptance_test.cpp
// checkpoints a negotiation, regency and dispute, then replays the answer and tonsure.
#include "pat/content/session_assembly.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <utility>

#include "save_campaign_fixture.hpp"
#include "save_replay.hpp"

TEST_CASE("SAVE-A1/A7: the M1 court resumes a plot and a timer from a saved command boundary") {
    using namespace pat;
    using namespace pat::sim;
    auto campaign = test::prepare_save_campaign();
    const auto& session = campaign.session;
    // The scenario opens the two paths on day one. An explicit timer continues a
    // chain independently of the automatic once gate (event engine §11.1).
    events::Timer delayed;
    delayed.due = campaign.world.today() + 7;
    delayed.scope = {events::ScopeKind::Realm, 0};
    delayed.event_key = events::event_key("plot.fuse_start");
    const auto timer = campaign.world.add_event_timer(delayed);
    REQUIRE(timer.has_value());
    auto live = content::launch_campaign(session, std::move(campaign.world), campaign.commands);
    const auto& world = live.world();
    const auto house = sim::game::player_dynasty(world);
    REQUIRE(world.exists(house));
    const auto head = world.dynasties().head[house.index()];
    const auto sovereign = world.crisis().realm.emperor;
    REQUIRE(live.submit({house, cmd::StartPlot{crisis::PlotKind::ChangeSovereign, head, sovereign, head}}));
    REQUIRE(live.tick().external_commands.applied == 1);
    const auto plot = world.crisis_plot_of(head);
    REQUIRE(world.find_crisis_plot(plot) != nullptr);
    REQUIRE(world.find_event_timer(*timer) != nullptr);
    REQUIRE(world.today() < delayed.due);
    const auto check_history = [&](const World& state, bool fired) {
        const auto& history = state.event_state().history;
        const auto launches_on = [&](Date date) {
            return std::ranges::count_if(history, [&](const events::HistoryEntry& entry) {
                return entry.event_key == delayed.event_key && entry.scope == delayed.scope &&
                       entry.outcome == events::HistoryOutcome::Fired && entry.date == date;
            });
        };
        CHECK(launches_on(Date::from_ymd(1703, 1, 1)) == 1);
        CHECK(launches_on(delayed.due) == (fired ? 1 : 0));
        CHECK(std::ranges::count(history, delayed.event_key, &events::HistoryEntry::event_key) ==
              (fired ? 2 : 1));
    };
    check_history(world, false);
    const auto before = world.compute_hash();
    const auto n = live.command_log().size();
    auto summary = summary_from_world(world);
    summary.scenario = world.game().setup.scenario_key;
    const auto checkpoint = serialize_save(world, live.pending_internal(), summary);

    REQUIRE(live.submit({house, cmd::LeavePlot{plot, head}}));
    REQUIRE(live.tick().external_commands.applied == 1);
    live.run_days(35);
    REQUIRE(world.find_event_timer(*timer) == nullptr);
    CHECK(world.find_crisis_plot(plot) == nullptr);
    check_history(world, true);
    REQUIRE(world.check_invariants().empty());

    const auto log = CommandLog::deserialize(live.command_log().serialize());
    REQUIRE(log.has_value());
    auto saved = deserialize_save(checkpoint, session.religion_rules.get());
    REQUIRE_MESSAGE(saved.has_value(), (saved ? "" : saved.error().message));
    REQUIRE(session.matches_crisis_hash(saved.value().summary.crisis_hash));
    REQUIRE(session.save_error(saved.value().world).empty());
    auto resumed = content::assemble_session(
        session, std::move(saved.value().world), std::move(saved.value().pending_internal));
    REQUIRE(resumed.world().compute_hash() == before);
    REQUIRE(resumed.world().find_crisis_plot(plot) != nullptr);
    REQUIRE(resumed.world().find_event_timer(*timer) != nullptr);
    check_history(resumed.world(), false);
    std::size_t replayed = 0;
    while (resumed.tick_count() < live.tick_count()) {
        replayed += test::replay_saved_day(resumed, log.value());
        if (resumed.world().today() < delayed.due)
            CHECK(resumed.world().find_event_timer(*timer) != nullptr);
    }
    REQUIRE(resumed.world().find_event_timer(*timer) == nullptr);
    check_history(resumed.world(), true);
    CHECK(replayed == 1);
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    CHECK(std::ranges::equal(resumed.pending_internal(), live.pending_internal()));
    REQUIRE(log.value().size() >= n);
    CHECK(std::ranges::equal(resumed.command_log().entries(), log.value().entries().subspan(n)));
}
