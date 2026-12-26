#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/score_system.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;

namespace {

constexpr DynastyId kRival(0);
constexpr DynastyId kPlayer(1);
constexpr Date kDayBefore = Date::from_ymd(1722, 12, 31);
constexpr Date kDeadline = Date::from_ymd(1723, 1, 1);
constexpr std::uint64_t kSeed = 7;

World goal_world(Goal primary) {
    World world(kDayBefore, kSeed);
    REQUIRE(world.enable_dynasty_mode());
    for (const auto house : {kRival, kPlayer}) {
        REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1)) == house);
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1675, 1, 1);
        const auto head = world.create_character(init);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(house, head));
    }

    auto realm = world.crisis().realm;
    realm.enabled = 1;
    realm.emperor = world.dynasties().head[kRival.index()];
    realm.throne_house = kRival;
    realm.line_house = kRival;
    realm.reign_start = Date::from_ymd(1703, 1, 1);
    realm.phase = realm.max_phase = 1;
    realm.phase_since = realm.reign_start;
    realm.stability_x100 = 5500;
    REQUIRE(world.set_crisis_realm(realm));
    pat::test::start_game(world, kPlayer, primary);
    return world;
}

Simulation goal_simulation(World world, const GameRules& rules = {}) {
    SimulationConfig config;
    config.game_rules = std::make_shared<const GameRules>(rules);
    config.goals_enabled = true;
    return Simulation(std::move(world), std::move(config));
}

}  // namespace

TEST_CASE("game goal system: THR-A5 resolves survival and records victory on the same tick") {
    auto initial = goal_world(Goal::Survive);
    REQUIRE(initial.create_dynasty(pat::core::StringId(3)).valid());
    auto simulation = goal_simulation(std::move(initial));
    simulation.add_system(make_goals_system());
    (void)simulation.tick();

    const auto& world = simulation.world();
    REQUIRE(world.today() == kDeadline);
    const auto* goal = world.find_goal(kPrimarySlot);
    REQUIRE(goal != nullptr);
    CHECK(goal->state == GoalState::Done);
    CHECK(goal->resolved == kDeadline);
    CHECK(goal->progress_ppm == kMaxGoalProgressPpm);
    CHECK(world.game().setup.status == GameStatus::Won);
    CHECK(world.game().setup.end_reason == EndReason::GoalReached);
    CHECK(world.game().setup.end_date == kDeadline);

    const auto entries = simulation.command_log().entries();
    REQUIRE(entries.size() == 2);
    for (const auto& entry : entries) {
        CHECK(entry.accepted());
        CHECK(entry.source == CommandSource::Internal);
        CHECK(entry.date == kDeadline);
    }
    const auto* resolve = std::get_if<cmd::ResolveGoal>(&entries[0].command.payload);
    REQUIRE(resolve != nullptr);
    CHECK(resolve->slot == kPrimarySlot);
    CHECK(resolve->state == GoalState::Done);
    const auto* end = std::get_if<cmd::EndGame>(&entries[1].command.payload);
    REQUIRE(end != nullptr);
    CHECK(end->status == GameStatus::Won);
    CHECK(end->reason == EndReason::GoalReached);

    const auto next_month = kDeadline.first_of_next_month();
    while (world.today() < next_month) {
        (void)simulation.tick();
    }
    CHECK(simulation.command_log().size() == 2);
    CHECK(world.find_goal(kPrimarySlot)->resolved == kDeadline);
}

TEST_CASE("game goal system: the player's extinction takes priority over survival victory") {
    auto initial = goal_world(Goal::Survive);
    const auto head = initial.dynasties().head[kPlayer.index()];
    GameRules rules;
    auto simulation = goal_simulation(std::move(initial), rules);
    simulation.add_system(make_goals_system());
    REQUIRE(simulation.submit({{}, cmd::Die{head, CauseOfDeath::Illness}}));
    (void)simulation.tick();

    const auto& world = simulation.world();
    REQUIRE(world.today() == kDeadline);
    REQUIRE(world.dynasty_extinct(kPlayer));
    REQUIRE(world.find_goal(kPrimarySlot) != nullptr);
    CHECK(world.find_goal(kPrimarySlot)->state == GoalState::Active);
    CHECK(world.find_goal(kPrimarySlot)->resolved == kNoDate);
    CHECK(world.game().setup.status == GameStatus::Running);
    const auto entries = simulation.command_log().entries();
    REQUIRE(entries.size() == 1);
    CHECK(entries.front().accepted());
    CHECK(std::holds_alternative<cmd::Die>(entries.front().command.payload));

    CommandContent content;
    content.game_rules = &rules;
    content.goals_enabled = true;
    content.goal_boundary = true;
    const auto resolve = validate(world, {{}, cmd::ResolveGoal{kPrimarySlot, GoalState::Done}}, content);
    REQUIRE_FALSE(resolve.has_value());
    CHECK(resolve.error().code == static_cast<std::uint16_t>(GameDenial::GameOver));
    const auto end = validate(world, {{}, cmd::EndGame{GameStatus::Won, EndReason::GoalReached}}, content);
    REQUIRE_FALSE(end.has_value());
    CHECK(end.error().code == static_cast<std::uint16_t>(GameDenial::GameOver));
}

TEST_CASE("game goal system: deadline failure allows an immediate free change and replays") {
    GameRules rules;
    rules.goals.min_stability = 56;
    auto initial = goal_world(Goal::Survive);
    auto simulation = goal_simulation(initial, rules);
    simulation.add_system(make_goals_system());
    ReplayRecorder recorder(kSeed, 435, kDayBefore, 1);

    REQUIRE(simulation.submit({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Office}}));
    (void)simulation.tick();
    recorder.after_tick(simulation);
    const auto& world = simulation.world();
    REQUIRE(world.today() == kDeadline);
    CHECK(world.game().setup.status == GameStatus::Running);
    const auto* failed = world.find_goal(kPrimarySlot);
    REQUIRE(failed != nullptr);
    CHECK(failed->state == GoalState::Failed);
    CHECK(failed->resolved == kDeadline);
    const auto deadline_log = simulation.command_log().entries();
    REQUIRE(deadline_log.size() == 2);
    REQUIRE(deadline_log[0].accepted());
    CHECK(deadline_log[0].source == CommandSource::External);
    REQUIRE(deadline_log[1].accepted());
    CHECK(deadline_log[1].source == CommandSource::Internal);
    const auto* resolve = std::get_if<cmd::ResolveGoal>(&deadline_log[1].command.payload);
    REQUIRE(resolve != nullptr);
    CHECK(resolve->slot == kPrimarySlot);
    CHECK(resolve->state == GoalState::Failed);

    REQUIRE(simulation.submit({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Throne}}));
    (void)simulation.tick();
    recorder.after_tick(simulation);
    const auto change_log = simulation.command_log().entries();
    REQUIRE(change_log.size() == 4);
    const auto& change = change_log[2];
    CHECK(change.accepted());
    CHECK(change.date == kDeadline + 1);
    CHECK(change.source == CommandSource::External);
    CHECK(std::holds_alternative<cmd::ChangeGoal>(change.command.payload));
    const auto& receipt = change_log[3];
    CHECK(receipt.accepted());
    CHECK(receipt.date == change.date);
    CHECK(receipt.source == CommandSource::Internal);
    CHECK(std::holds_alternative<cmd::RecordKeyDecision>(receipt.command.payload));
    CHECK(world.game().setup.status == GameStatus::Running);
    CHECK(world.game().setup.goal_changes == 0);
    const auto* replacement = world.find_goal(kPrimarySlot);
    REQUIRE(replacement != nullptr);
    CHECK(replacement->goal == Goal::Throne);
    CHECK(replacement->state == GoalState::Active);

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(simulation)));
    REQUIRE(replay.has_value());
    REQUIRE(replay.value().commands.size() == 2);
    CHECK(std::holds_alternative<cmd::SetGoal>(replay.value().commands[0].command.payload));
    CHECK(std::holds_alternative<cmd::ChangeGoal>(replay.value().commands[1].command.payload));
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto playback = goal_simulation(initial, rules);
        playback.add_system(make_goals_system());
        const auto result = play_replay(playback, replay.value());
        INFO(result.error);
        REQUIRE(result.ok);
        CHECK(playback.world().compute_hash() == world.compute_hash());
        CHECK(playback.command_log() == simulation.command_log());
    }
}

TEST_CASE("game goal system: secondary survival resolves at the deadline while the game stays running") {
    auto simulation = goal_simulation(goal_world(Goal::Office));
    simulation.add_system(make_goals_system());
    REQUIRE(simulation.submit({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Survive}}));
    (void)simulation.tick();

    const auto& world = simulation.world();
    const auto* secondary = world.find_goal(kSecondarySlot);
    REQUIRE(secondary != nullptr);
    CHECK(secondary->state == GoalState::Done);
    CHECK(secondary->resolved == kDeadline);
    CHECK(world.game().setup.status == GameStatus::Running);
    const auto entries = simulation.command_log().entries();
    REQUIRE(entries.size() == 2);
    REQUIRE(entries[0].accepted());
    REQUIRE(entries[1].accepted());
    CHECK(entries[1].date == kDeadline);
    CHECK(entries[1].source == CommandSource::Internal);
    const auto* resolution = std::get_if<cmd::ResolveGoal>(&entries[1].command.payload);
    REQUIRE(resolution != nullptr);
    CHECK(resolution->slot == kSecondarySlot);
}

TEST_CASE("game goal system: January resolution uses the snapshot with the configured score weights") {
    auto world = goal_world(Goal::Score);
    (void)world.add_influence(kPlayer, 30000, InfluenceReason::Scenario);
    GameRules rules;
    rules.goals.score_snapshots = 1;
    auto expected = GameStatus::Won;
    SUBCASE("the configured influence weight puts the player first") {}
    SUBCASE("with zero influence weight the rival wins the tie") {
        rules.influence = 0;
        expected = GameStatus::Running;
    }

    auto simulation = goal_simulation(std::move(world), rules);
    simulation.add_system(make_score_system(rules, {kRival}));
    simulation.add_system(make_goals_system());
    (void)simulation.tick();

    const auto& result = simulation.world();
    REQUIRE(result.find_score_snapshot(1723, kPlayer) != nullptr);
    REQUIRE(result.find_score_snapshot(1723, kRival) != nullptr);
    CHECK(result.game().setup.status == expected);
    const auto* goal = result.find_goal(kPrimarySlot);
    REQUIRE(goal != nullptr);
    CHECK(goal->resolved == (expected == GameStatus::Won ? kDeadline : kNoDate));
}
