#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/runner.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

#include "event_compile_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::events;
using namespace std::chrono_literals;

namespace {

constexpr Date kStart = Date::from_ymd(1703, 1, 1);
constexpr Scope kScope{ScopeKind::Dynasty, 0};
constexpr std::uint64_t kSeed = 7;

std::shared_ptr<const EventSet> runtime_set() {
    static const std::shared_ptr<const EventSet> set = [] {
        auto compiled = pat::event_fixture::compile_event_files({{"events/dev_runtime.pd", R"(
event "dev.open" {
    scope = dynasty
    type = hidden
    category = general
    on = monthly_pulse
    immediate = { set_flag = dev_immediate }
    after = { set_flag = dev_after }
}
event "dev.blocked" {
    scope = dynasty
    type = hidden
    category = general
    on = monthly_pulse
    trigger = { has_flag = dev_ready }
}
)"}},
                                                                {},
                                                                Catalog::standard());
        INFO(compiled.all_errors());
        REQUIRE(compiled.ok());
        auto result = std::make_shared<EventSet>(std::move(*compiled.set));
        // These authoring requests have no natural producers in the test session.
        for (auto& event : result->events) {
            event.on.clear();
        }
        EventDef once = *result->find(event_key("dev.open"));
        once.id = "dev.once";
        once.key = event_key(once.id);
        once.once = OnceMode::Scope;
        EventDef window = once;
        window.id = "dev.window";
        window.key = event_key(window.id);
        window.once = OnceMode::None;
        window.has_window = true;
        window.window_from = (kStart - 10).days();
        window.window_to = (kStart - 1).days();
        result->events.push_back(std::move(once));
        result->events.push_back(std::move(window));
        std::ranges::sort(result->events, {}, &EventDef::key);
        return result;
    }();
    return set;
}

Simulation make_sim(bool developer = true) {
    Simulation simulation(demo::make_world({kSeed, 2, 2, 1}));
    install_event_systems(simulation, runtime_set(), Catalog::standard());
    simulation.set_developer_mode(developer);
    return simulation;
}

Command
fire(std::string_view id, bool force = false, DynastyId actor = kDeveloperActor, Scope scope = kScope) {
    return Command{actor, cmd::FireEvent{event_key(id), scope, force}};
}

std::size_t fired(const World& world, std::string_view id) {
    return static_cast<std::size_t>(
        std::ranges::count_if(world.event_state().history, [&](const HistoryEntry& entry) {
            return entry.event_key == event_key(id) && entry.outcome == HistoryOutcome::Fired;
        }));
}

std::shared_ptr<const EventSet> without_open() {
    auto replacement = std::make_shared<EventSet>(*runtime_set());
    std::erase_if(replacement->events,
                  [](const EventDef& event) { return event.key == event_key("dev.open"); });
    return replacement;
}

}  // namespace

TEST_CASE("event dev runtime: launch authority and scope are validated at the command boundary") {
    auto simulation = make_sim();
    Command request = fire("dev.open");
    Rejection expected = Rejection::NotAuthorized;
    SUBCASE("developer actor requires developer mode") {
        simulation.set_developer_mode(false);
    }
    SUBCASE("an ordinary house cannot launch authoring events") {
        request = fire("dev.open", false, DynastyId(0));
    }
    SUBCASE("the system actor cannot force a launch") {
        request = fire("dev.open", true, DynastyId{});
    }
    SUBCASE("force still requires an existing scope") {
        request = fire("dev.open", true, kDeveloperActor, Scope{ScopeKind::Dynasty, 999});
        expected = Rejection::UnknownEntity;
    }
    SUBCASE("force still requires the declared root kind") {
        request = fire("dev.open", true, kDeveloperActor, Scope{ScopeKind::Realm, 0});
        expected = Rejection::InvalidArgument;
    }
    REQUIRE(simulation.submit(request));
    (void)simulation.tick();
    REQUIRE(simulation.command_log().size() == 1);
    CHECK(simulation.command_log().entries().front().outcome == expected);
    CHECK(fired(simulation.world(), "dev.open") == 0);
}

TEST_CASE("event dev runtime: normal launches honor gates and force uses the ordinary resolution path") {
    auto simulation = make_sim();
    REQUIRE(simulation.submit(fire("dev.open")));
    REQUIRE(simulation.submit(fire("dev.blocked")));
    REQUIRE(simulation.submit(fire("dev.window")));
    REQUIRE(simulation.submit(fire("dev.once")));
    REQUIRE(simulation.submit(fire("dev.once")));
    (void)simulation.tick();
    CHECK(fired(simulation.world(), "dev.open") == 1);
    CHECK(fired(simulation.world(), "dev.blocked") == 0);
    CHECK(fired(simulation.world(), "dev.window") == 0);
    CHECK(fired(simulation.world(), "dev.once") == 1);
    CHECK(simulation.world().find_event_flag(kScope, event_key("dev_immediate")) != nullptr);
    CHECK(simulation.world().find_event_flag(kScope, event_key("dev_after")) != nullptr);
    for (const auto& entry : simulation.command_log().entries()) {
        CHECK(entry.accepted());
    }
    REQUIRE(simulation.submit(fire("dev.blocked", true)));
    REQUIRE(simulation.submit(fire("dev.window", true)));
    REQUIRE(simulation.submit(fire("dev.once", true)));
    (void)simulation.tick();
    CHECK(fired(simulation.world(), "dev.blocked") == 1);
    CHECK(fired(simulation.world(), "dev.window") == 1);
    CHECK(fired(simulation.world(), "dev.once") == 2);
    (void)simulation.tick();
    CHECK(fired(simulation.world(), "dev.open") == 1);
    CHECK(fired(simulation.world(), "dev.once") == 2);
}

TEST_CASE("event dev runtime: repeated accepted launches survive command log and replay round trips") {
    auto simulation = make_sim();
    ReplayRecorder recorder(kSeed, 0, kStart, 1);
    REQUIRE(simulation.submit(fire("dev.open")));
    REQUIRE(simulation.submit(fire("dev.open")));
    (void)simulation.tick();
    recorder.after_tick(simulation);
    (void)simulation.tick();
    recorder.after_tick(simulation);
    CHECK(fired(simulation.world(), "dev.open") == 2);
    const auto log = CommandLog::deserialize(simulation.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == simulation.command_log());
    REQUIRE(log.value().size() == 2);
    CHECK(log.value().entries()[0].command.actor == kDeveloperActor);
    CHECK(log.value().entries()[0].command == log.value().entries()[1].command);
    const auto replay = deserialize_replay(serialize_replay(recorder.finish(simulation)));
    REQUIRE(replay.has_value());
    REQUIRE(replay.value().commands.size() == 2);
    auto playback = make_sim();
    const auto result = play_replay(playback, replay.value());
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(playback.world().compute_hash() == simulation.world().compute_hash());
    CHECK(fired(playback.world(), "dev.open") == 2);
}

TEST_CASE("event dev runtime: rule reload reconciles deleted events and marks replay as interrupted") {
    auto simulation = make_sim();
    World state = simulation.world();
    REQUIRE(state.set_event_cooldown({kScope, event_key("dev.open"), kForever}));
    REQUIRE(state.set_event_cooldown({kScope, event_key("dev.once"), kForever}));
    Timer timer;
    timer.due = kStart + 10;
    timer.scope = kScope;
    timer.event_key = event_key("dev.open");
    REQUIRE(state.add_event_timer(timer).has_value());
    timer.event_key = event_key("dev.once");
    REQUIRE(state.add_event_timer(timer).has_value());
    Instance instance;
    instance.event_key = event_key("dev.open");
    instance.scope = kScope;
    instance.recipient = DynastyId(0);
    instance.fired_on = kStart;
    REQUIRE(state.enqueue_event_instance(instance).has_value());
    instance.event_key = event_key("dev.once");
    REQUIRE(state.enqueue_event_instance(instance).has_value());
    simulation.restore_state(std::move(state), {});
    const auto replacement = without_open();
    simulation.set_developer_mode(false);
    CHECK_FALSE(simulation.reload_events(replacement));
    CHECK(simulation.event_set() == runtime_set());
    simulation.set_developer_mode(true);
    CHECK_FALSE(simulation.reload_events(nullptr));
    REQUIRE(simulation.reload_events(replacement));
    CHECK(simulation.world().today() == kStart);
    CHECK(simulation.tick_count() == 0);
    CHECK(simulation.event_set() == replacement);
    REQUIRE(simulation.world().event_state().timers.size() == 1);
    CHECK(simulation.world().event_state().timers.front().event_key == event_key("dev.once"));
    REQUIRE(simulation.world().event_state().queue.size() == 1);
    CHECK(simulation.world().event_state().queue.front().event_key == event_key("dev.once"));
    CHECK(simulation.world().find_event_cooldown(kScope, event_key("dev.open")) == nullptr);
    CHECK(simulation.world().find_event_cooldown(kScope, event_key("dev.once")) != nullptr);
    REQUIRE(simulation.command_log().size() == 1);
    const auto& marker = simulation.command_log().entries().front();
    CHECK(marker.source == CommandSource::Internal);
    CHECK(std::holds_alternative<cmd::EventSetReloaded>(marker.command.payload));
    REQUIRE(simulation.reload_events(replacement));
    CHECK(simulation.command_log().size() == 1);  // identical rules do not interrupt a session again
    ReplayRecorder recorder(kSeed, 0, kStart);
    const auto replay = deserialize_replay(serialize_replay(recorder.finish(simulation)));
    REQUIRE(replay.has_value());
    auto playback = make_sim();
    const auto result = play_replay(playback, replay.value());
    CHECK_FALSE(result.ok);
    CHECK(result.ticks_run == 0);
    CHECK(result.error.find("reloaded event rules") != std::string::npos);
    CHECK(playback.tick_count() == 0);
    REQUIRE(simulation.submit(fire("dev.open", true)));
    REQUIRE(simulation.submit(fire("dev.blocked", true)));
    (void)simulation.tick();
    CHECK(simulation.command_log().entries()[1].outcome == Rejection::UnknownEntity);
    CHECK(fired(simulation.world(), "dev.blocked") == 1);
}

TEST_CASE("event dev runtime: paused runner reload publishes reconciled state on the same day") {
    auto simulation = make_sim();
    World state = simulation.world();
    REQUIRE(state.set_event_cooldown({kScope, event_key("dev.open"), kForever}));
    simulation.restore_state(std::move(state), {});
    SimulationRunner runner(std::move(simulation));
    const auto before = runner.latest_snapshot();
    const auto version = runner.snapshot_version();
    REQUIRE(before->find_event_cooldown(kScope, event_key("dev.open")) != nullptr);
    runner.start();
    REQUIRE(runner.request_event_reload(without_open()));
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (runner.snapshot_version() == version && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(1ms);
    }
    const auto after = runner.latest_snapshot();
    const auto updated_version = runner.snapshot_version();
    runner.stop();
    CHECK(updated_version > version);
    CHECK(after != before);
    CHECK(after->today() == before->today());
    CHECK(after->find_event_cooldown(kScope, event_key("dev.open")) == nullptr);
    CHECK(runner.ticks_done() == 0);
    CHECK(runner.speed() == Speed::Paused);
    CHECK(runner.simulation_when_stopped().event_set()->find(event_key("dev.open")) == nullptr);
}
