#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/runner.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <future>
#include <latch>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "game_goal_fixture.hpp"

using namespace pat::sim;
using namespace std::chrono_literals;

namespace {

demo::Config small_config(std::uint64_t seed = 1) {
    demo::Config c;
    c.seed = seed;
    c.dynasties = 4;
    c.provinces = 20;
    c.characters_per_dynasty = 4;
    return c;
}

class FirstDayGate final : public System {
public:
    FirstDayGate(std::promise<void>& reached, std::latch& release) : reached_(reached), release_(release) {}

    [[nodiscard]] std::string_view name() const override { return "runner day gate"; }
    [[nodiscard]] Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext&) override {
        if (world.calendar().tick_count() == 1) {
            reached_.set_value();
            release_.wait();
        }
    }

private:
    std::promise<void>& reached_;
    std::latch& release_;
};

}  // namespace

TEST_CASE("runner: a snapshot exists from the start and the runner begins paused") {
    SimulationRunner runner(demo::make_simulation(small_config()));
    const auto snapshot = runner.latest_snapshot();
    REQUIRE(snapshot != nullptr);
    CHECK(snapshot->today() == Date::from_ymd(1703, 1, 1));
    CHECK(runner.speed() == Speed::Paused);

    runner.start();
    std::this_thread::sleep_for(50ms);
    CHECK(runner.ticks_done() == 0);  // paused: nothing runs
    runner.stop();
}

TEST_CASE("runner: step() advances exactly the requested number of days while paused") {
    SimulationRunner runner(demo::make_simulation(small_config()));
    runner.start();
    runner.step(10);
    REQUIRE(runner.wait_for_ticks(10, 5000ms));
    std::this_thread::sleep_for(50ms);
    CHECK(runner.ticks_done() == 10);

    const auto snapshot = runner.latest_snapshot();
    CHECK(snapshot->today() == Date::from_ymd(1703, 1, 1) + 10);
    runner.stop();
}

TEST_CASE("runner: unlimited speed runs freely and pausing stops it with a final snapshot") {
    SimulationRunner runner(demo::make_simulation(small_config()));
    runner.start();
    runner.set_speed(Speed::Unlimited);
    REQUIRE(runner.wait_for_ticks(2000, 20000ms));

    runner.set_speed(Speed::Paused);
    std::this_thread::sleep_for(100ms);  // let the in-flight tick finish
    const std::int64_t stopped_at = runner.ticks_done();
    std::this_thread::sleep_for(100ms);
    CHECK(runner.ticks_done() == stopped_at);  // really paused

    // The published snapshot is the final state, not an older one.
    const auto snapshot = runner.latest_snapshot();
    CHECK(snapshot->calendar().tick_count() == stopped_at);
    runner.stop();
}

TEST_CASE("runner: campaign endings interrupt unlimited playback and queued steps") {
    namespace campaign = pat::test::campaign;
    game::GameRules rules;
    auto date = rules.goals.survive_deadline;
    auto goal = game::Goal::Survive;
    auto expected = game::GameStatus::Won;
    bool bulk_step = false;
    SUBCASE("victory during unlimited playback") {}
    SUBCASE("time up during a bulk step") {
        date = rules.goals.end_date;
        goal = game::Goal::Office;
        expected = game::GameStatus::TimeUp;
        bulk_step = true;
    }

    auto world = campaign::goal_world(goal, date - 1);
    const auto head = world.dynasties().head[campaign::kPlayer.index()];
    RunnerConfig config;
    config.max_snapshots_per_second = 1.0;
    config.pause_on_game_end = true;
    SimulationRunner runner(campaign::campaign_simulation(std::move(world), rules), config);
    runner.start();
    if (bulk_step) {
        runner.step(10);
    } else {
        runner.set_speed(Speed::Unlimited);
    }
    REQUIRE(runner.wait_for_ticks(1, 5000ms));
    const auto ending = runner.latest_snapshot();
    CHECK(runner.speed() == Speed::Paused);
    CHECK(ending->today() == date);
    CHECK(ending->game().setup.status == expected);
    CHECK_FALSE(runner.wait_for_ticks(2, 30ms));

    const Command continue_game{campaign::kPlayer, cmd::ChangeGoal{game::kPrimarySlot, game::Goal::Sandbox}};
    auto continued = runner.submit_decision(continue_game);
    REQUIRE(continued.valid());
    REQUIRE(continued.wait_for(5000ms) == std::future_status::ready);
    const auto result = continued.get();
    REQUIRE(result.world != nullptr);
    CHECK(result.outcome == Rejection::None);
    CHECK(result.world->today() == date + 1);
    CHECK(result.world->game().setup.status == game::GameStatus::Sandbox);
    runner.step(1);
    REQUIRE(runner.wait_for_ticks(3, 5000ms));

    REQUIRE(runner.submit({{}, cmd::Die{head, CauseOfDeath::Illness}}));
    runner.set_speed(Speed::Unlimited);
    REQUIRE(runner.wait_for_ticks(4, 5000ms));
    const auto loss = runner.latest_snapshot();
    CHECK(runner.speed() == Speed::Paused);
    CHECK(loss->today() == date + 3);
    CHECK(loss->game().setup.status == game::GameStatus::Lost);
}

TEST_CASE("runner: the sandbox deadline pauses only when its summary is first flagged") {
    namespace campaign = pat::test::campaign;
    game::GameRules rules;
    rules.goals.change_lock_months = 0;
    const auto date = rules.goals.end_date;
    auto goal = game::Goal::Sandbox;
    SUBCASE("already in sandbox") {}
    SUBCASE("change goal on the deadline") {
        goal = game::Goal::Office;
    }
    auto world = campaign::goal_world(goal, date - 1);
    if (goal == game::Goal::Sandbox) {
        REQUIRE(world.enter_sandbox());
    }
    RunnerConfig config;
    config.max_snapshots_per_second = 1.0;
    config.pause_on_game_end = true;
    SimulationRunner runner(campaign::campaign_simulation(std::move(world), rules), config);
    runner.start();
    if (goal != game::Goal::Sandbox) {
        REQUIRE(runner.submit({campaign::kPlayer, cmd::ChangeGoal{game::kPrimarySlot, game::Goal::Sandbox}}));
    }
    runner.set_speed(Speed::Unlimited);
    REQUIRE(runner.wait_for_ticks(1, 5000ms));
    const auto ending = runner.latest_snapshot();
    CHECK(runner.speed() == Speed::Paused);
    CHECK(ending->today() == date);
    CHECK(ending->game().setup.status == game::GameStatus::Sandbox);
    CHECK((ending->game().setup.flags & game::kGameSummaryShown) != 0);

    runner.set_speed(Speed::Unlimited);
    REQUIRE(runner.wait_for_ticks(3, 5000ms));
    CHECK(runner.speed() == Speed::Unlimited);
}

TEST_CASE("runner: paced speeds follow the configured rate and never skip days") {
    RunnerConfig config;
    config.days_per_second = {0.0, 100.0, 200.0, 400.0, 800.0, 1600.0, 0.0};
    SimulationRunner runner(demo::make_simulation(small_config()), config);
    runner.start();

    const auto begin = SimulationRunner::Clock::now();
    runner.set_speed(Speed::X1);  // 100 days per second
    REQUIRE(runner.wait_for_ticks(30, 10000ms));
    const auto elapsed = SimulationRunner::Clock::now() - begin;
    runner.set_speed(Speed::Paused);

    // 30 days at 100 days/s take about 0.3 s; allow slack for slow machines but not for "too fast".
    CHECK(elapsed >= 200ms);

    std::this_thread::sleep_for(50ms);
    const auto snapshot = runner.latest_snapshot();
    CHECK(snapshot->calendar().tick_count() == runner.ticks_done());
    CHECK(snapshot->today() == Date::from_ymd(1703, 1, 1) + static_cast<int>(runner.ticks_done()));
    runner.stop();
}

TEST_CASE("runner: changing speed takes effect promptly") {
    RunnerConfig config;
    config.days_per_second = {0.0, 2.0, 3.0, 8.0, 20.0, 40.0, 0.0};
    SimulationRunner runner(demo::make_simulation(small_config()), config);
    runner.start();
    runner.set_speed(Speed::X1);  // 2 days/s: far too slow for the check below
    std::this_thread::sleep_for(50ms);

    runner.set_speed(Speed::Unlimited);  // must wake the sleeping thread immediately
    CHECK(runner.wait_for_ticks(500, 10000ms));
    runner.stop();
}

TEST_CASE("runner: snapshots seen by another thread are consistent and monotonic") {
    constexpr int kSteps = 128;
    SimulationRunner runner(demo::make_simulation(small_config(3)));
    runner.start();

    std::latch initial_read{1};
    int problems = 0;
    int distinct_ticks = 0;
    std::int64_t last_tick = -1;
    std::jthread reader([&](std::stop_token stop) {
        std::uint64_t last_version = 0;
        const auto read_snapshot = [&] {
            const std::uint64_t version = runner.snapshot_version();
            const auto snapshot = runner.latest_snapshot();
            const std::int64_t tick = snapshot->calendar().tick_count();
            if (tick < last_tick || version < last_version) {
                ++problems;
            }
            if (tick != last_tick) {
                if (!snapshot->check_invariants().empty() ||
                    snapshot->today() != Date::from_ymd(1703, 1, 1) + static_cast<int>(tick)) {
                    ++problems;
                }
                ++distinct_ticks;
            }
            last_tick = tick;
            last_version = version;
        };

        read_snapshot();
        initial_read.count_down();
        while (!stop.stop_requested()) {
            read_snapshot();
            std::this_thread::yield();
        }
        // The owner stops the runner before requesting our stop, so the final snapshot is published.
        read_snapshot();
    });

    initial_read.wait();
    runner.step(kSteps);
    const bool finished = runner.wait_for_ticks(kSteps, 30000ms);
    runner.stop();
    reader.request_stop();
    reader.join();

    REQUIRE(finished);
    CHECK(problems == 0);
    CHECK(distinct_ticks >= 2);
    CHECK(last_tick == kSteps);
}

TEST_CASE("runner: commands submitted from the UI thread are applied") {
    SimulationRunner runner(demo::make_simulation(small_config()));
    runner.start();

    const DynastyId target(0);
    const std::int32_t before = runner.latest_snapshot()->dynasties().honor[target.index()];
    for (int i = 0; i < 50; ++i) {
        REQUIRE(runner.submit(Command{DynastyId(), cmd::AdjustHonor{target, 1}}));
    }
    runner.step(2);
    REQUIRE(runner.wait_for_ticks(2, 5000ms));
    std::this_thread::sleep_for(30ms);

    const std::int32_t after = runner.latest_snapshot()->dynasties().honor[target.index()];
    CHECK(after == before + 50);
    runner.stop();
}

TEST_CASE("runner: one paused decision identifies the second identical command in the day log") {
    World world(Date::from_ymd(1703, 1, 1), 1);
    const auto house = world.create_dynasty(pat::core::StringId(0));
    CharacterInit init{};
    init.dynasty = house;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto member = world.create_character(init);
    const Command kill{house, cmd::KillCharacter{member}};
    const Command honor{{}, cmd::AdjustHonor{house, 1}};
    Simulation simulation(world);
    simulation.restore_state(std::move(world), {honor});
    REQUIRE(simulation.submit(kill));

    SimulationRunner runner(std::move(simulation));
    CHECK_FALSE(runner.submit_decision(kill).valid());
    runner.start();
    auto decision = runner.submit_decision(kill);
    REQUIRE(decision.valid());
    REQUIRE(decision.wait_for(5000ms) == std::future_status::ready);
    const auto result = decision.get();
    REQUIRE(result.world != nullptr);
    CHECK(result.outcome == Rejection::UnknownEntity);
    CHECK(result.world == runner.latest_snapshot());
    CHECK(result.world->calendar().tick_count() == 1);
    CHECK_FALSE(result.world->is_alive(member));
    runner.stop();
    CHECK(runner.ticks_done() == 1);

    const auto log = runner.simulation_when_stopped().command_log().entries();
    REQUIRE(log.size() == 3);
    CHECK(log[0].source == CommandSource::Internal);
    CHECK(log[1].source == CommandSource::External);
    CHECK(log[2].source == CommandSource::External);
    CHECK(log[1].command == log[2].command);
    CHECK(log[1].outcome == Rejection::None);
    CHECK(log[2].outcome == result.outcome);
}

TEST_CASE("runner: an in-flight tick that misses a decision is followed by one paused day") {
    std::promise<void> reached;
    auto in_flight = reached.get_future();
    std::latch release{1};
    Simulation simulation = demo::make_simulation(small_config());
    simulation.add_system(std::make_unique<FirstDayGate>(reached, release));
    SimulationRunner runner(std::move(simulation));
    runner.start();
    runner.set_speed(Speed::Unlimited);
    const auto status = in_flight.wait_for(5000ms);
    if (status != std::future_status::ready) {
        release.count_down();
    }
    REQUIRE(status == std::future_status::ready);

    auto decision = runner.submit_decision(Command{{}, cmd::AdjustHonor{DynastyId(0), 1}});
    runner.set_speed(Speed::Paused);
    release.count_down();
    REQUIRE(decision.valid());
    REQUIRE(decision.wait_for(5000ms) == std::future_status::ready);
    const auto result = decision.get();
    REQUIRE(result.world != nullptr);
    CHECK(result.outcome == Rejection::None);
    CHECK(result.world->calendar().tick_count() == 2);
    std::this_thread::sleep_for(30ms);
    CHECK(runner.ticks_done() == 2);
}

TEST_CASE("runner: a decision keeps its own published day at unlimited speed") {
    RunnerConfig config;
    config.max_snapshots_per_second = 1.0;
    SimulationRunner runner(demo::make_simulation(small_config()), config);
    runner.start();
    runner.set_speed(Speed::Unlimited);
    const Command honor{{}, cmd::AdjustHonor{DynastyId(0), 1}};
    auto decision = runner.submit_decision(honor);
    REQUIRE(decision.valid());
    REQUIRE(decision.wait_for(5000ms) == std::future_status::ready);
    const auto result = decision.get();
    REQUIRE(result.world != nullptr);
    CHECK(result.outcome == Rejection::None);
    REQUIRE(runner.wait_for_ticks(result.world->calendar().tick_count() + 3, 5000ms));
    runner.stop();
    CHECK(runner.latest_snapshot()->today() > result.world->today());

    const auto log = runner.simulation_when_stopped().command_log().entries();
    const LoggedCommand* entry = nullptr;
    for (const auto& candidate : log) {
        if (candidate.source == CommandSource::External) {
            REQUIRE(entry == nullptr);
            entry = &candidate;
        }
    }
    REQUIRE(entry != nullptr);
    CHECK(entry->command == honor);
    CHECK(entry->date == result.world->today());
    CHECK(entry->outcome == result.outcome);
}

TEST_CASE("runner: a full queue refuses a decision and stopping resolves a queued decision") {
    const Command honor{{}, cmd::AdjustHonor{DynastyId(0), 1}};
    SUBCASE("full external queue") {
        SimulationConfig config;
        config.external_queue_capacity = 2;
        SimulationRunner runner(Simulation(World(Date::from_ymd(1703, 1, 1), 1), config));
        runner.start();
        REQUIRE(runner.submit(honor));
        REQUIRE(runner.submit(honor));
        CHECK_FALSE(runner.submit_decision(honor).valid());
        runner.stop();
        CHECK(runner.ticks_done() == 0);
    }
    SUBCASE("paused by stopping before the next paced day") {
        RunnerConfig config;
        config.days_per_second[static_cast<std::size_t>(Speed::X1)] = 0.01;
        SimulationRunner runner(demo::make_simulation(small_config()), config);
        runner.start();
        runner.set_speed(Speed::X1);
        REQUIRE(runner.wait_for_ticks(1, 5000ms));
        auto decision = runner.submit_decision(honor);
        REQUIRE(decision.valid());
        CHECK_FALSE(runner.submit_decision(honor).valid());
        runner.stop();
        CHECK(runner.ticks_done() == 1);
        REQUIRE(decision.wait_for(0ms) == std::future_status::ready);
        CHECK(decision.get().world == nullptr);
        CHECK_FALSE(runner.submit_decision(honor).valid());
    }
}

TEST_CASE("runner: a run through the thread equals a direct run (determinism is not affected by threading)") {
    const int days = 500;
    Simulation direct = demo::make_simulation(small_config(8));
    direct.run_days(days);

    SimulationRunner runner(demo::make_simulation(small_config(8)));
    runner.start();
    runner.set_speed(Speed::Unlimited);
    REQUIRE(runner.wait_for_ticks(days, 30000ms));
    runner.set_speed(Speed::Paused);
    runner.stop();

    // The runner may have run a few extra ticks before pausing; compare at exactly `days` by replaying.
    Simulation& sim = runner.simulation_when_stopped();
    REQUIRE(sim.tick_count() >= days);
    Simulation again = demo::make_simulation(small_config(8));
    again.run_days(static_cast<int>(sim.tick_count()));
    CHECK(sim.world().compute_hash() == again.world().compute_hash());
    CHECK(again.world().today() == sim.world().today());
    CHECK(direct.tick_count() == days);
}

TEST_CASE("runner: reviewed decisions require the same paused boundary and an empty queue") {
    SimulationRunner runner(demo::make_simulation(small_config(17)));
    const Command honor{{}, cmd::AdjustHonor{DynastyId(0), 1}};
    runner.start();
    CHECK_FALSE(runner.submit_reviewed_decision(honor, runner.latest_snapshot()).valid());

    const auto request_review = [&] {
        auto request = runner.request_checkpoint(CheckpointKind::OrderReview);
        REQUIRE(request.valid());
        REQUIRE(request.wait_for(5000ms) == std::future_status::ready);
        auto point = request.get();
        REQUIRE(point.before_orders != nullptr);
        return point;
    };
    const auto point = request_review();
    REQUIRE(point.world == runner.latest_snapshot());
    CHECK(point.before_orders->today() == point.world->today() + 1);
    CHECK(runner.ticks_done() == 0);

    SUBCASE("a second client replaces the first quote on the same day") {
        const auto second = request_review();
        REQUIRE(second.world == point.world);
        CHECK_FALSE(runner.submit_reviewed_decision(honor, point.before_orders).valid());
        CHECK_FALSE(runner.submit_reviewed_decision(honor, {}).valid());
        CHECK(runner.ticks_done() == 0);

        auto chosen = runner.submit_reviewed_decision(honor, second.before_orders);
        REQUIRE(chosen.valid());
        REQUIRE(chosen.wait_for(5000ms) == std::future_status::ready);
        const auto result = chosen.get();
        REQUIRE(result.world != nullptr);
        CHECK(result.outcome == Rejection::None);
        CHECK(result.world->today() == second.before_orders->today());
        CHECK(runner.ticks_done() == 1);
    }
    SUBCASE("an invalid order does not advance the day") {
        const Command unauthorized{DynastyId(0), cmd::AdjustHonor{DynastyId(0), 1}};
        CHECK_FALSE(runner.submit_reviewed_decision(unauthorized, point.before_orders).valid());
        CHECK(runner.ticks_done() == 0);
        CHECK(runner.latest_snapshot() == point.world);
    }
    SUBCASE("a pending external order would change the quoted terms") {
        REQUIRE(runner.submit(honor));
        CHECK_FALSE(runner.submit_reviewed_decision(honor, point.before_orders).valid());
        CHECK_FALSE(runner.request_checkpoint(CheckpointKind::OrderReview).valid());
        CHECK(runner.ticks_done() == 0);
    }
    SUBCASE("changing the day invalidates the first review") {
        runner.step(1);
        CHECK_FALSE(runner.submit_reviewed_decision(honor, point.before_orders).valid());
        REQUIRE(runner.wait_for_ticks(1, 5000ms));
        CHECK_FALSE(runner.submit_reviewed_decision(honor, point.before_orders).valid());
        const auto refresh = request_review();
        auto chosen = runner.submit_reviewed_decision(honor, refresh.before_orders);
        REQUIRE(chosen.valid());
        REQUIRE(chosen.wait_for(5000ms) == std::future_status::ready);
        const auto result = chosen.get();
        REQUIRE(result.world != nullptr);
        CHECK(result.outcome == Rejection::None);
        CHECK(result.world->today() == point.world->today() + 2);
        CHECK_FALSE(runner.submit_reviewed_decision(honor, refresh.before_orders).valid());
        CHECK(runner.ticks_done() == 2);
    }
}

TEST_CASE("runner: a checkpoint preserves queued commands while paused and does not advance time") {
    const auto config = small_config(321);
    SimulationRunner runner(demo::make_simulation(config));
    CHECK_FALSE(runner.request_checkpoint().valid());
    runner.start();
    runner.step(90);  // quarterly rewards have been emitted but not applied
    REQUIRE(runner.wait_for_ticks(90, 5000ms));
    auto request = runner.request_checkpoint();
    REQUIRE(request.valid());
    REQUIRE(request.wait_for(5000ms) == std::future_status::ready);
    auto point = request.get();
    REQUIRE(point.world != nullptr);
    CHECK(point.world->calendar().tick_count() == 90);
    CHECK(runner.ticks_done() == 90);
    REQUIRE_FALSE(point.pending_internal.empty());
    CHECK(point.before_orders == nullptr);

    runner.step(1);
    REQUIRE(runner.wait_for_ticks(91, 5000ms));
    auto last = runner.request_checkpoint();
    REQUIRE(last.valid());
    runner.stop();
    CHECK_FALSE(runner.request_checkpoint().valid());
    REQUIRE(last.wait_for(0ms) == std::future_status::ready);
    Simulation resumed = demo::make_simulation(config);
    resumed.restore_state(*point.world, std::move(point.pending_internal));
    resumed.run_days(1);
    CHECK(resumed.world().compute_hash() == last.get().world->compute_hash());
    CHECK(point.world->calendar().tick_count() == 90);
}

TEST_CASE("runner: stop() is idempotent and the destructor stops a running thread") {
    {
        SimulationRunner runner(demo::make_simulation(small_config()));
        runner.start();
        runner.set_speed(Speed::Unlimited);
        std::this_thread::sleep_for(20ms);
        runner.stop();
        runner.stop();
        CHECK_FALSE(runner.running());
    }
    {
        SimulationRunner runner(demo::make_simulation(small_config()));
        runner.start();
        runner.set_speed(Speed::Unlimited);
        std::this_thread::sleep_for(20ms);
    }  // destructor joins without hanging
    CHECK(true);
}
