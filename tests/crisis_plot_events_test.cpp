#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "crisis_plot_fixture.hpp"

namespace {

using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;
using namespace pat::sim::events;

Scope character(CharacterId id) {
    return {ScopeKind::Character, id.value()};
}
Scope dynasty(DynastyId id) {
    return {ScopeKind::Dynasty, id.value()};
}

}  // namespace

TEST_CASE("crisis plot events: accepted membership changes preserve their scopes after same-day closure") {
    Fixture f;
    const auto catalog = Catalog::engine();
    const auto* change_action = catalog.find_on_action_code(action::kPlotChanged);
    REQUIRE(change_action != nullptr);
    CHECK_FALSE(change_action->dormant);
    REQUIRE(change_action->roles.size() == 2);
    CHECK(change_action->roles[0].name == "organizer");
    CHECK(change_action->roles[1].name == "member");
    REQUIRE(change_action->provides.size() == 2);
    CHECK(change_action->provides[1].name == "emperor");
    CHECK(change_action->provides[0].name == "candidate");

    const auto emperor = f.head(kCrown);
    const auto organizer = f.head(kOrganizer);
    const auto associate = f.person(kOrganizer);
    Simulation simulation = f.simulation();
    const auto dispatcher = install_event_systems(simulation, std::make_shared<const EventSet>(), catalog);
    const auto plot = simulation.world().crisis().realm.next_plot_id;
    const Command join{kOrganizer, cmd::JoinPlot{plot, kOrganizer, associate}};
    REQUIRE(simulation.submit(f.start_order()));
    REQUIRE(simulation.submit(join));
    REQUIRE(simulation.submit(join));  // a repeated join must produce no on-action
    REQUIRE(simulation.submit({kOrganizer, cmd::LeavePlot{plot, associate}}));
    REQUIRE(simulation.submit({kOrganizer, cmd::LeavePlot{plot, organizer}}));
    const auto& tick = simulation.tick();
    CHECK(tick.external_commands.applied == 4);
    CHECK(tick.external_commands.rejected == 1);
    CHECK(simulation.world().find_crisis_plot(plot) == nullptr);

    const auto& occurrences = dispatcher->occurrences();
    REQUIRE(std::ranges::count(occurrences, action::kPlotChanged, &Occurrence::action) == 4);
    REQUIRE(std::ranges::count(occurrences, action::kCrisisPhaseChanged, &Occurrence::action) == 1);
    const auto phase = std::ranges::find(occurrences, action::kCrisisPhaseChanged, &Occurrence::action);
    CHECK(phase->param == 2);  // the second member takes the crisis from calm to plots
    const std::array members{organizer, associate, associate, organizer};
    constexpr std::array operations{1, 2, 3, 3};
    std::size_t i = 0;
    for (const auto& occurrence : occurrences) {
        if (occurrence.action == action::kCrisisPhaseChanged)
            CHECK(i == 2);
        if (occurrence.action != action::kPlotChanged)
            continue;
        CHECK(occurrence.param == operations[i]);
        CHECK(occurrence.param2 == plot);
        CHECK(occurrence.provided[1] == character(emperor));
        CHECK(occurrence.root_count == 2);
        CHECK(occurrence.roots[0] == dynasty(kOrganizer));
        CHECK(occurrence.roots[1] == character(members[i]));
        CHECK(occurrence.provided[0] == character(f.candidate));
        ++i;
    }
}

TEST_CASE("crisis plot events: a discovery launches once after the plot is removed and replays") {
    Fixture f;
    f.rules->balance.plot_detect_base = 1000;
    f.rules->balance.plot_detect_cap = 1000;
    const auto catalog = Catalog::engine();
    const auto* discovery_action = catalog.find_on_action_code(action::kPlotDiscovered);
    REQUIRE(discovery_action != nullptr);
    CHECK_FALSE(discovery_action->dormant);

    EventDef discovery;
    discovery.id = "test.plot_discovered";
    discovery.key = event_key(discovery.id);
    discovery.scope = ScopeKind::Dynasty;
    discovery.on = {{action::kPlotDiscovered, 0}};
    discovery.saved_names = {"candidate", "emperor", "informer"};
    discovery.provided_saved = 3;
    const auto emperor = f.head(kCrown);
    auto set = std::make_shared<EventSet>();
    set->events.push_back(discovery);

    auto live = f.simulation();
    const auto dispatcher = install_event_systems(live, set, catalog);
    const auto plot = live.world().crisis().realm.next_plot_id;
    ReplayRecorder recorder(kSeed, 413, kStart, 1);
    REQUIRE(live.submit(f.start_order()));
    auto due = kStart + 1;
    while (!is_weekly_slot(plot, due)) {
        ++due;
    }
    while (live.world().today() <= due) {
        (void)live.tick();
        recorder.after_tick(live);
    }

    CHECK(live.world().find_crisis_plot(plot) == nullptr);
    REQUIRE(std::ranges::count(dispatcher->occurrences(), action::kPlotDiscovered, &Occurrence::action) == 1);
    REQUIRE(dispatcher->launches().size() == 1);
    const auto& launch = dispatcher->launches().front();
    CHECK(launch.key == discovery.key);
    CHECK(launch.param == static_cast<std::int32_t>(plot));
    CHECK(launch.scope == dynasty(kOrganizer));
    CHECK(launch.saved[0] == character(f.candidate));
    CHECK(launch.saved[1] == character(emperor));
    CHECK(launch.saved[2] == Scope{});  // weekly discovery has no informer

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    auto reproduced = f.simulation();
    const auto again = install_event_systems(reproduced, set, catalog);
    REQUIRE(play_replay(reproduced, replay.value()).ok);
    CHECK(again->launches() == dispatcher->launches());
    CHECK(reproduced.world().compute_hash() == live.world().compute_hash());

    // The dated outcome is still in the ring after replay, but it does not launch on a later tick.
    (void)reproduced.tick();
    CHECK(again->launches().empty());
    CHECK(std::ranges::count(
              reproduced.world().event_state().history, discovery.key, &HistoryEntry::event_key) == 1);
}
