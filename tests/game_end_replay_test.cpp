#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "game_goal_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;

using namespace pat::test::campaign;

namespace {

SaveData round_trip(const Simulation& simulation) {
    const auto& world = simulation.world();
    auto loaded = deserialize_save(serialize_save(world, simulation.pending_internal()));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().summary.game_status == static_cast<std::uint8_t>(world.game().setup.status));
    CHECK(loaded.value().world.game() == world.game());
    CHECK(loaded.value().world.compute_hash() == world.compute_hash());
    return std::move(loaded.value());
}

}  // namespace

TEST_CASE("game end: victory and time up survive saves and replay through sandbox and extinction") {
    GameRules rules;
    rules.offered_goals[static_cast<std::size_t>(Goal::Sandbox)] = false;
    auto end_date = rules.goals.survive_deadline;
    auto primary = Goal::Survive;
    auto status = GameStatus::Won;
    auto reason = EndReason::GoalReached;
    auto won_date = end_date;
    SUBCASE("victory") {}
    SUBCASE("time up") {
        end_date = rules.goals.end_date;
        primary = Goal::Office;
        status = GameStatus::TimeUp;
        reason = EndReason::TimeUp;
        won_date = kNoDate;
    }

    const auto start = end_date - 1;
    const auto initial = goal_world(primary, start);
    const auto head = initial.dynasties().head[kPlayer.index()];
    auto live = campaign_simulation(initial, rules);
    ReplayRecorder recorder(kSeed, 437, start, 1);
    (void)live.tick();
    recorder.after_tick(live);
    const auto& world = live.world();
    REQUIRE(world.game().setup.status == status);
    CHECK(world.game().setup.end_reason == reason);
    CHECK(world.game().setup.end_date == end_date);
    CHECK(world.game().setup.won_date == won_date);

    auto saved = round_trip(live);
    auto resumed = campaign_simulation(initial, rules);
    resumed.restore_state(std::move(saved.world), std::move(saved.pending_internal));

    const Command continue_game{kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}};
    REQUIRE(live.submit(continue_game));
    REQUIRE(resumed.submit(continue_game));
    (void)live.tick();
    (void)resumed.tick();
    recorder.after_tick(live);
    REQUIRE(world.game().setup.status == GameStatus::Sandbox);
    CHECK(world.game().setup.end_date == end_date);
    CHECK(world.game().setup.won_date == won_date);
    CHECK(world.game().setup.goal_changes == 0);
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    saved = round_trip(live);
    resumed.restore_state(std::move(saved.world), std::move(saved.pending_internal));

    const Command extinction{{}, cmd::Die{head, CauseOfDeath::Illness}};
    REQUIRE(live.submit(extinction));
    REQUIRE(resumed.submit(extinction));
    (void)live.tick();
    (void)resumed.tick();
    recorder.after_tick(live);
    REQUIRE(world.game().setup.status == GameStatus::Lost);
    CHECK(world.game().setup.end_reason == EndReason::Extinction);
    CHECK(world.game().setup.end_date == end_date + 2);
    CHECK(world.game().setup.won_date == won_date);
    CHECK(resumed.world().compute_hash() == world.compute_hash());
    (void)round_trip(live);

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    const std::vector<ReplayCommand> expected{{end_date + 1, continue_game}, {end_date + 2, extinction}};
    CHECK(replay.value().commands == expected);
    auto playback = campaign_simulation(initial, rules);
    const auto result = play_replay(playback, replay.value());
    INFO(result.error);
    REQUIRE(result.ok);
    CHECK(playback.world().compute_hash() == world.compute_hash());
    CHECK(playback.command_log() == live.command_log());
}
