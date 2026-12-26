#include "pat/sim/command_log.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/score.hpp"

#include <doctest/doctest.h>

#include <array>
#include <string_view>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;

namespace {

constexpr DynastyId kPlayer(0);
constexpr DynastyId kRival(1);
constexpr Date kStart = Date::from_ymd(1703, 1, 1);

struct Fixture {
    World world{kStart, 7};
    GameRules rules;
    CommandContent content;
    CommandLog log;
    CharacterId head;

    explicit Fixture(Goal initial_goal = Goal::Survive, bool started = true) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kPlayer);
        REQUIRE(world.create_dynasty(pat::core::StringId(2)) == kRival);
        CharacterInit init;
        init.birth_date = Date::from_ymd(1675, 1, 1);
        init.dynasty = kPlayer;
        head = world.create_character(init);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(kPlayer, head));
        if (started) {
            pat::test::start_game(world, kPlayer, initial_goal);
        }
        content.game_rules = &rules;
        content.goals_enabled = true;
    }

    GoalRow row(std::uint8_t slot = kPrimarySlot) const {
        const auto* goal = world.find_goal(slot);
        REQUIRE(goal != nullptr);
        return *goal;
    }

    void advance_to(Date date) {
        while (world.today() < date) {
            (void)world.advance_day();
        }
    }

    void set_realm() {
        crisis::Realm realm;
        realm.enabled = 1;
        realm.throne_house = kPlayer;
        realm.line_house = kPlayer;
        realm.emperor = head;
        realm.reign_start = world.today();
        realm.stability_x100 = 5500;
        REQUIRE(world.set_crisis_realm(realm));
    }

    ApplyStats run(const Command& command, CommandSource source = CommandSource::External) {
        return process_commands(world, {&command, 1}, source, log, content);
    }

    CommandError denied(const Command& command, GameDenial code) const {
        const auto result = validate(world, command, content);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == static_cast<std::uint16_t>(code));
        return result.error();
    }

    void check_note(std::string_view key) const {
        const auto notes = world.chronicle(kPlayer);
        REQUIRE_FALSE(notes.empty());
        const auto& note = notes.back();
        CHECK(note.date == world.today());
        CHECK(note.kind == ChronicleKind::Note);
        CHECK(note.a == head);
        CHECK(note.param == events::chronicle_event_param(events::event_key(key)));
    }
};

}  // namespace

TEST_CASE("game goal commands: only the day-zero system can set the initial primary goal") {
    const Command select{{}, cmd::SetGoal{kPrimarySlot, Goal::Office}};
    Fixture observer(Goal::Survive, false);
    (void)observer.denied(select, GameDenial::NoGame);

    Fixture fixture;
    SUBCASE("the calendar has not advanced") {}
    SUBCASE("tick one consumes the external start queue") {
        fixture.advance_to(kStart + 1);
        (void)fixture.denied(select, GameDenial::AlreadyStarted);
        fixture.content.start_boundary = true;
    }
    CHECK(fixture.denied({kPlayer, select.payload}, GameDenial::InternalOnly).reason ==
          Rejection::NotAuthorized);
    CHECK(fixture.run(select, CommandSource::Internal).rejected == 1);
    REQUIRE(fixture.run(select).applied == 1);
    CHECK(fixture.row().goal == Goal::Office);
    CHECK(fixture.row().chosen == fixture.world.today());
    CHECK(fixture.world.game().setup.goal_changes == 0);
    CHECK(fixture.world.game().setup.last_goal_change == kStart);

    fixture.advance_to(kStart + 2);
    fixture.content.start_boundary = true;
    (void)fixture.denied(select, GameDenial::AlreadyStarted);
    pat::test::require_valid(fixture.world);
}

TEST_CASE("game goal commands: first secondary is free and uses the offered goals") {
    Fixture fixture;
    fixture.advance_to(kStart + 1);
    const Command set_secondary{kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Office}};
    fixture.rules.offered_goals[static_cast<std::size_t>(Goal::Office)] = false;
    (void)fixture.denied(set_secondary, GameDenial::GoalNotOffered);
    fixture.rules.offered_goals[static_cast<std::size_t>(Goal::Office)] = true;
    fixture.content.goals_enabled = false;
    (void)fixture.denied(set_secondary, GameDenial::GoalNotOffered);
    fixture.content.goals_enabled = true;
    fixture.content.game_rules = nullptr;
    (void)fixture.denied(set_secondary, GameDenial::GoalNotOffered);
    fixture.content.game_rules = &fixture.rules;

    (void)fixture.denied({kRival, set_secondary.payload}, GameDenial::NotPlayer);
    (void)fixture.denied({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Survive}}, GameDenial::SameGoal);
    (void)fixture.denied({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Sandbox}},
                         GameDenial::SandboxSecondary);
    (void)fixture.denied({kPlayer, cmd::SetGoal{kSecondarySlot, static_cast<Goal>(99)}},
                         GameDenial::UnknownGoal);
    (void)fixture.denied({kPlayer, cmd::SetGoal{99, Goal::Office}}, GameDenial::SlotTaken);
    (void)fixture.denied({kPlayer, cmd::ChangeGoal{kSecondarySlot, Goal::Office}}, GameDenial::SlotTaken);
    REQUIRE(fixture.run(set_secondary).applied == 1);
    (void)fixture.denied({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Score}}, GameDenial::SlotTaken);
    CHECK(fixture.row(kSecondarySlot).goal == Goal::Office);
    CHECK(fixture.row(kSecondarySlot).chosen == fixture.world.today());
    CHECK(fixture.world.game().setup.goal_changes == 0);
    CHECK(fixture.world.game().setup.last_goal_change == kStart);
}

TEST_CASE("game goal commands: paid changes respect the lock and reset progress once") {
    Fixture fixture(Goal::Office);
    fixture.rules.goals.change_lock_months = 2;
    const Command change{kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Score}};
    const auto unlock = date_plus_months(kStart, 2);
    CHECK(fixture.denied(change, GameDenial::GoalLocked).retry_on == unlock);
    (void)fixture.denied({{}, change.payload}, GameDenial::NotPlayer);
    (void)fixture.denied({kRival, change.payload}, GameDenial::NotPlayer);
    (void)fixture.denied({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Office}}, GameDenial::SameGoal);
    fixture.advance_to(unlock);
    auto old = fixture.row();
    old.hold_since = kStart;
    old.progress_ppm = 400'000;
    REQUIRE(fixture.world.set_goal(old));
    const std::array commands{change, Command{kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Throne}}};
    const auto stats =
        process_commands(fixture.world, commands, CommandSource::External, fixture.log, fixture.content);
    CHECK(stats.applied == 1);
    CHECK(stats.rejected == 1);
    CHECK(fixture.world.game().setup.goal_changes == 1);
    CHECK(fixture.world.game().setup.last_goal_change == unlock);
    GoalRow expected;
    expected.goal = Goal::Score;
    expected.chosen = unlock;
    CHECK(fixture.row() == expected);
    pat::test::require_valid(fixture.world);
}

TEST_CASE("game goal commands: failure records the cause and unlocks one free replacement") {
    Fixture fixture;
    fixture.rules.goals.survive_deadline = kStart;
    fixture.content.goal_boundary = true;
    const Command failure{{}, cmd::ResolveGoal{kPrimarySlot, GoalState::Failed}};
    REQUIRE(fixture.run(failure, CommandSource::Internal).applied == 1);
    CHECK(fixture.row().state == GoalState::Failed);
    CHECK(fixture.row().resolved == kStart);
    CHECK(fixture.world.game().setup.status == GameStatus::Running);
    fixture.check_note("chronicle.game.goal_failed");
    const auto notes = fixture.world.chronicle(kPlayer).size();
    CHECK(fixture.run(failure, CommandSource::Internal).rejected == 1);
    CHECK(fixture.world.chronicle(kPlayer).size() == notes);

    fixture.advance_to(kStart + 1);
    const Command replace{kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Throne}};
    fixture.rules.goals.failed_free_change = false;
    (void)fixture.denied(replace, GameDenial::GoalLocked);
    fixture.rules.goals.failed_free_change = true;
    REQUIRE(fixture.run(replace).applied == 1);
    CHECK(fixture.world.game().setup.goal_changes == 0);
    CHECK(fixture.world.game().setup.last_goal_change == kStart + 1);
    CHECK(fixture.row().state == GoalState::Active);
    CHECK(fixture.row().resolved == kNoDate);
    (void)fixture.denied({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Office}}, GameDenial::GoalLocked);
}

TEST_CASE("game goal commands: resolve and victory require a trusted monthly boundary") {
    Fixture fixture;
    fixture.set_realm();
    fixture.rules.goals.survive_deadline = kStart;
    const Command resolve{{}, cmd::ResolveGoal{kPrimarySlot, GoalState::Done}};
    const Command victory{{}, cmd::EndGame{GameStatus::Won, EndReason::GoalReached}};
    (void)fixture.denied(resolve, GameDenial::InternalOnly);
    (void)fixture.denied(victory, GameDenial::InternalOnly);
    SUBCASE("day one is the only monthly boundary") {
        fixture.advance_to(kStart + 1);
        fixture.content.goal_boundary = true;
        (void)fixture.denied(resolve, GameDenial::InternalOnly);
    }
    SUBCASE("an authentic resolution precedes victory") {
        fixture.content.goal_boundary = true;
        (void)fixture.denied({kPlayer, resolve.payload}, GameDenial::InternalOnly);
        (void)fixture.denied({{}, cmd::ResolveGoal{kPrimarySlot, GoalState::Active}},
                             GameDenial::UnknownGoal);
        (void)fixture.denied({{}, cmd::ResolveGoal{kPrimarySlot, GoalState::Failed}}, GameDenial::None);
        (void)fixture.denied({{}, cmd::EndGame{GameStatus::TimeUp, EndReason::TimeUp}}, GameDenial::None);
        (void)fixture.denied(victory, GameDenial::None);
        CHECK(fixture.run(resolve).rejected == 1);
        CHECK(fixture.run(victory).rejected == 1);
        REQUIRE(fixture.run(resolve, CommandSource::Internal).applied == 1);
        CHECK(fixture.row().state == GoalState::Done);
        CHECK(fixture.row().progress_ppm == kMaxGoalProgressPpm);
        CHECK(fixture.world.game().setup.status == GameStatus::Running);
        fixture.check_note("chronicle.game.goal_completed");
        REQUIRE(fixture.run(victory, CommandSource::Internal).applied == 1);
        CHECK(fixture.world.game().setup.status == GameStatus::Won);
        CHECK(fixture.world.game().setup.won_date == kStart);
        (void)fixture.denied({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Score}}, GameDenial::GameOver);
        REQUIRE(fixture.run({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}}).applied == 1);
        CHECK(fixture.world.game().setup.status == GameStatus::Sandbox);
        CHECK(fixture.world.game().setup.end_reason == EndReason::GoalReached);
        CHECK(fixture.world.game().setup.goal_changes == 0);
        (void)fixture.denied({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Score}}, GameDenial::GameOver);
        (void)fixture.denied({kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Score}}, GameDenial::GameOver);
        pat::test::require_valid(fixture.world);
    }
}

TEST_CASE("game goal commands: secondary completion earns its bonus without winning") {
    Fixture fixture(Goal::Score);
    fixture.set_realm();
    fixture.rules.goals.survive_deadline = kStart;
    REQUIRE(fixture.run({{}, cmd::SetGoal{kSecondarySlot, Goal::Survive}}).applied == 1);
    fixture.content.goal_boundary = true;
    const auto score_before = dynasty_score(fixture.world, fixture.rules, kPlayer).total();
    REQUIRE(fixture.run({{}, cmd::ResolveGoal{kSecondarySlot, GoalState::Done}}, CommandSource::Internal)
                .applied == 1);
    CHECK(fixture.row(kSecondarySlot).state == GoalState::Done);
    CHECK(dynasty_score(fixture.world, fixture.rules, kPlayer).total() == score_before + 200);
    (void)fixture.denied({{}, cmd::EndGame{GameStatus::Won, EndReason::GoalReached}}, GameDenial::None);
    CHECK(fixture.world.game().setup.status == GameStatus::Running);
}

TEST_CASE("game goal commands: time up permits a free explicit sandbox transition") {
    Fixture fixture;
    REQUIRE(fixture.world.end_game(GameStatus::TimeUp, EndReason::TimeUp, kStart));
    REQUIRE(fixture.run({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}}).applied == 1);
    CHECK(fixture.world.game().setup.status == GameStatus::Sandbox);
    CHECK(fixture.world.game().setup.end_reason == EndReason::TimeUp);
    CHECK(fixture.world.game().setup.goal_changes == 0);
    CHECK(fixture.row().goal == Goal::Sandbox);
    CHECK(fixture.row().state == GoalState::Active);
}
