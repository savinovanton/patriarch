#include "pat/sim/command_log.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"

#include <doctest/doctest.h>

#include "game_goal_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::game;

using namespace pat::test::campaign;
constexpr Date kStart = Date::from_ymd(1703, 1, 1);

struct Fixture {
    World world = goal_world(Goal::Survive, kStart);
    GameRules rules;
    CommandContent content;
    CommandLog log;
    CharacterId player_head;
    ProvinceId player_province;
    ProvinceId rival_province;

    Fixture() {
        player_head = world.dynasties().head[kPlayer.index()];
        const auto population = pat::core::Fixed32::from_int(10);
        player_province = world.create_province(pat::core::StringId(3), kPlayer, population);
        rival_province = world.create_province(pat::core::StringId(4), kRival, population);
        REQUIRE(player_province.valid());
        REQUIRE(rival_province.valid());
        content.game_rules = &rules;
        content.goals_enabled = true;
    }

    ApplyStats run(const Command& command, CommandSource source = CommandSource::External) {
        return process_commands(world, {&command, 1}, source, log, content);
    }

    void check_blocked(const Command& command) {
        const auto verdict = validate(world, command, content);
        REQUIRE_FALSE(verdict.has_value());
        CHECK(verdict.error().reason == Rejection::InvalidState);
        CHECK(verdict.error().code == static_cast<std::uint16_t>(GameDenial::GameOver));

        REQUIRE(run(command).rejected == 1);
        CHECK(log.entries().back().outcome == Rejection::InvalidState);
    }
};

const Command kContinueInSandbox{kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}};

}  // namespace

TEST_CASE_FIXTURE(Fixture, "game end gate: a win or timeout blocks the player until sandbox resumes play") {
    const Command player_action{kPlayer, cmd::SetProvinceOwner{player_province, kRival}};
    REQUIRE(validate(world, player_action, content).has_value());

    SUBCASE("victory") {
        REQUIRE(world.end_game(GameStatus::Won, EndReason::GoalReached, world.today()));
    }
    SUBCASE("timeout") {
        REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));
    }

    check_blocked(player_action);
    CHECK(world.provinces().owner[player_province.index()] == kPlayer);
    check_blocked({kPlayer, cmd::AdjustRelation{kPlayer, kRival}});
    check_blocked({kPlayer, cmd::ChangeGoal{kSecondarySlot, Goal::Sandbox}});
    check_blocked({kPlayer, cmd::SetGoal{kPrimarySlot, Goal::Sandbox}});

    const Command rival_action{kRival, cmd::SetProvinceOwner{rival_province, kPlayer}};
    REQUIRE(validate(world, rival_action, content).has_value());
    REQUIRE(run(rival_action, CommandSource::Internal).applied == 1);
    CHECK(world.provinces().owner[rival_province.index()] == kPlayer);

    const Command internal_player_action{kPlayer, cmd::SetDynastyHead{kPlayer, player_head}};
    REQUIRE(validate(world, internal_player_action, content, CommandSource::Internal).has_value());
    REQUIRE(run(internal_player_action, CommandSource::Internal).applied == 1);

    REQUIRE(validate(world, kContinueInSandbox, content).has_value());
    REQUIRE(run(kContinueInSandbox).applied == 1);
    CHECK(game_status(world) == GameStatus::Sandbox);
    REQUIRE(run(player_action).applied == 1);
    CHECK(world.provinces().owner[player_province.index()] == kRival);
}

TEST_CASE_FIXTURE(Fixture, "game end gate: an extinct player cannot enter sandbox") {
    REQUIRE(world.die(player_head, CauseOfDeath::Illness));
    REQUIRE(world.end_game(GameStatus::Lost, EndReason::Extinction, world.today()));

    check_blocked({kPlayer, cmd::SetProvinceOwner{player_province, kRival}});
    check_blocked(kContinueInSandbox);
    CHECK(game_status(world) == GameStatus::Lost);

    const auto honor = world.dynasties().honor[kRival.index()];
    REQUIRE(run({{}, cmd::AdjustHonor{kRival, 11}}, CommandSource::Internal).applied == 1);
    CHECK(world.dynasties().honor[kRival.index()] == honor + 11);
}
