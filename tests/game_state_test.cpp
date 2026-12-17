// E30-T02: the game start and goal tables of the World (docs/dev/game-start-model.md section 6): the
// observer world, GameSetup, the goal slots, the end of the game, key decisions, score snapshots, the
// invariants GS-1...GS-8, the read-only query API and a model test of random sequences of writes against a
// simplified model. Saving and hashing: E30-T03.

#include "pat/core/fixed.hpp"
#include "pat/core/rng.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;
using pat::core::StringId;

TEST_CASE("game: founding texts") {
    const std::vector<std::string> reserved{"Ёлкин", "Romanov", "Орловых"};
    CHECK(founding_texts_ok({"Орлов", "Петровых", "", 0, 0}, reserved));
    CHECK(founding_texts_ok({"O'Neil", "Smith-Jones", "За дом", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"ёлкин", "Петровых", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"Иванов", "rOMANOV", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"Иванов", "орловых", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"--", "Петровых", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"Иванов", "Петровых", " -'", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"И", "Петровых", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({std::string(25, 'a'), "Петровых", "", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"Иванов", "Петровых", "\xD0", 0, 0}, reserved));
    CHECK_FALSE(founding_texts_ok({"Иванов", "Петровых", "123", 0, 0}, reserved));
}

namespace {

Date start_day() {
    return Date::from_ymd(1703, 1, 1);
}

constexpr std::uint32_t kLone = 2;   // a dynasty with one person: it dies out with them
constexpr std::uint32_t kEmpty = 3;  // a dynasty without people: extinct from the start

struct Fixture {
    World world{start_day(), 1703};
    CharacterId lone;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 4; ++i) {
            REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        }
        person(0);
        person(0);
        person(1);
        lone = person(kLone);
    }

    CharacterId person(std::uint32_t dynasty) {
        CharacterInit init;
        init.dynasty = DynastyId(dynasty);
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const CharacterId id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    void advance(int days) {
        for (int i = 0; i < days; ++i) {
            world.advance_day();
        }
    }
};

Setup setup_for(std::uint32_t dynasty, Date start = start_day()) {
    Setup row;
    row.scenario_key = "m1";
    row.start_date = start;
    row.player = DynastyId(dynasty);
    return row;
}

GoalRow goal_row(std::uint8_t slot, Goal goal, Date chosen) {
    GoalRow row;
    row.slot = slot;
    row.goal = goal;
    row.chosen = chosen;
    return row;
}

KeyDecision decision(Date date, std::uint8_t weight, std::uint16_t tag = 78) {
    KeyDecision row;
    row.date = date;
    row.tag = tag;
    row.weight = weight;
    row.before.score = 100;
    row.before.members = 4;
    row.after_due = date + 365;
    return row;
}

}  // namespace

TEST_CASE("game: the observer world has no game and nothing writes one without it") {
    Fixture f;
    World& world = f.world;
    CHECK(world.game() == State{});
    CHECK_FALSE(has_game(world));
    CHECK_FALSE(player_dynasty(world).valid());
    CHECK_FALSE(is_player(world, DynastyId(0)));
    CHECK(game_status(world) == GameStatus::None);
    CHECK(goal(world, kPrimarySlot) == nullptr);
    CHECK(goal_progress_ppm(world, kPrimarySlot) == 0);
    CHECK_FALSE(founded_house(world));
    CHECK(custom_texts(world) == nullptr);
    pat::test::require_valid(world);

    CHECK_FALSE(world.set_goal(goal_row(0, Goal::Survive, start_day())));
    CHECK_FALSE(world.note_goal_change(start_day(), true));
    CHECK_FALSE(world.end_game(GameStatus::Lost, EndReason::Extinction, start_day()));
    CHECK_FALSE(world.enter_sandbox());
    CHECK_FALSE(world.set_game_summary_shown(true));
    CHECK(world.append_key_decision(decision(start_day(), 5)).outcome == DecisionOutcome::Refused);
    CHECK_FALSE(world.complete_key_decision(1, {}));
    CHECK_FALSE(world.set_score_snapshot({1703, DynastyId(0), 10}));
    CHECK(world.game() == State{});
}

TEST_CASE("game: create_game writes the setup and the primary goal and refuses a bad start") {
    Fixture f;
    World& world = f.world;

    SUBCASE("a house of the scenario") {
        REQUIRE(world.create_game(setup_for(1), Goal::Survive));
        const Setup& s = world.game().setup;
        CHECK(s.present == 1);
        CHECK(s.status == GameStatus::Running);
        CHECK(s.end_reason == EndReason::None);
        CHECK(s.last_goal_change == start_day());
        CHECK(s.next_decision_seq == 1);
        CHECK(s.goal_changes == 0);
        CHECK(has_game(world));
        CHECK(is_player(world, DynastyId(1)));
        CHECK_FALSE(is_player(world, DynastyId(0)));
        CHECK_FALSE(is_player(world, DynastyId{}));
        CHECK(player_dynasty(world) == DynastyId(1));
        CHECK(game_status(world) == GameStatus::Running);
        REQUIRE(goal(world, kPrimarySlot) != nullptr);
        CHECK(goal(world, kPrimarySlot)->goal == Goal::Survive);
        CHECK(goal(world, kPrimarySlot)->chosen == start_day());
        CHECK(goal(world, kSecondarySlot) == nullptr);
        CHECK_FALSE(founded_house(world));
        CHECK(custom_texts(world) == nullptr);
        pat::test::require_valid(world);
        CHECK_FALSE(world.create_game(setup_for(0), Goal::Office));  // one game
        CHECK(player_dynasty(world) == DynastyId(1));
    }
    SUBCASE("a founded house keeps its texts") {
        Setup row = setup_for(0);
        row.flags = kGameFounded;
        row.custom = {"Волконские", "рода Волконских", "Служу государю", 3, 2};
        REQUIRE(world.create_game(row, Goal::Throne));
        CHECK(founded_house(world));
        REQUIRE(custom_texts(world) != nullptr);
        CHECK(custom_texts(world)->surname == "Волконские");
        CHECK(custom_texts(world)->coat == 3);
        pat::test::require_valid(world);
    }
    SUBCASE("a refused start changes nothing") {
        CHECK_FALSE(world.create_game(setup_for(kEmpty), Goal::Survive));              // died out
        CHECK_FALSE(world.create_game(setup_for(9), Goal::Survive));                   // unknown
        CHECK_FALSE(world.create_game(setup_for(0, start_day() + 1), Goal::Survive));  // not today
        CHECK_FALSE(world.create_game(setup_for(0), static_cast<Goal>(0)));
        CHECK_FALSE(world.create_game(setup_for(0), static_cast<Goal>(6)));
        for (const char* key : {"", "M1", "m 1", "-m1", "boyar/plot", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}) {
            Setup row = setup_for(0);
            row.scenario_key = key;
            CHECK_FALSE(world.create_game(row, Goal::Survive));
        }
        Setup row = setup_for(0);
        row.status = GameStatus::Running;  // the caller does not choose it
        CHECK_FALSE(world.create_game(row, Goal::Survive));
        row = setup_for(0);
        row.goal_changes = 1;
        CHECK_FALSE(world.create_game(row, Goal::Survive));
        row = setup_for(0);
        row.flags = kGameWasWon;
        CHECK_FALSE(world.create_game(row, Goal::Survive));
        row = setup_for(0);
        row.custom.surname = "Орлов";  // texts without the founded flag
        CHECK_FALSE(world.create_game(row, Goal::Survive));
        row = setup_for(0);
        row.flags = kGameFounded;  // the flag without texts
        CHECK_FALSE(world.create_game(row, Goal::Survive));
        CHECK(world.game() == State{});
        pat::test::require_valid(world);
    }
    SUBCASE("texts of a founded house are checked") {
        const auto founded = [&](CustomTexts texts) {
            Setup row = setup_for(0);
            row.flags = kGameFounded;
            row.custom = std::move(texts);
            return world.create_game(row, Goal::Survive);
        };
        CHECK_FALSE(founded({"Орлов", "рода Орловых", std::string(161, 'a'), 0, 0}));
        CHECK_FALSE(founded({std::string(49, 'a'), "рода", "", 0, 0}));
        CHECK_FALSE(founded({"Орлов", std::string(65, 'a'), "", 0, 0}));
        CHECK_FALSE(founded({"Ор\nлов", "рода", "", 0, 0}));                     // a control character
        CHECK_FALSE(founded({"Орлов", "рода", std::string("\xC2\x85"), 0, 0}));  // a C1 control
        CHECK_FALSE(founded({"Орлов", "рода", "\xD0", 0, 0}));                   // a broken sequence
        CHECK_FALSE(founded({"", "рода", "", 0, 0}));
        CHECK_FALSE(founded({"Орлов", "", "", 0, 0}));
        CHECK(founded({"Орлов", "рода Орловых", "", 0, 0}));  // the motto may be empty
    }
    SUBCASE("a world outside dynasty mode takes no game") {
        World plain(start_day(), 1);
        plain.create_dynasty(StringId(1));
        CHECK_FALSE(plain.create_game(setup_for(0), Goal::Survive));
    }
}

TEST_CASE("game: goal slots") {
    Fixture f;
    World& world = f.world;
    REQUIRE(world.create_game(setup_for(0), Goal::Survive));
    f.advance(40);
    const Date now = world.today();

    SUBCASE("the secondary goal and the replacement of the primary one") {
        REQUIRE(world.set_goal(goal_row(kSecondarySlot, Goal::Office, now)));
        CHECK(goal(world, kSecondarySlot)->goal == Goal::Office);
        CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, Goal::Survive, now)));  // one goal, two slots
        CHECK(goal(world, kSecondarySlot)->goal == Goal::Office);
        GoalRow primary = *goal(world, kPrimarySlot);
        primary.goal = Goal::Throne;
        primary.chosen = now;
        primary.hold_since = now;
        primary.progress_ppm = 250'000;
        REQUIRE(world.set_goal(primary));
        CHECK(goal_progress_ppm(world, kPrimarySlot) == 250'000);
        CHECK(world.game().goals.size() == 2);
        pat::test::require_valid(world);
    }
    SUBCASE("the sandbox goal is a primary one only") {
        CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, Goal::Sandbox, now)));
        CHECK(world.set_goal(goal_row(kPrimarySlot, Goal::Sandbox, now)));
    }
    SUBCASE("shape") {
        GoalRow row = goal_row(kSecondarySlot, Goal::Score, now);
        CHECK_FALSE(world.set_goal(goal_row(2, Goal::Score, now)));  // unknown slot
        CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, static_cast<Goal>(6), now)));
        CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, Goal::Score, now + 1)));  // chosen in the future
        CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, Goal::Score, start_day() - 1)));
        row.progress_ppm = 1'000'001;
        CHECK_FALSE(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Survive, now);
        row.streak = 1;  // only the score goal counts a streak
        CHECK_FALSE(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Survive, now);
        row.hold_since = now;  // only office and throne hold
        CHECK_FALSE(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Office, now);
        row.hold_since = now - 1;  // before the choice
        CHECK_FALSE(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Office, now);
        row.state = GoalState::Done;  // resolved without a date
        CHECK_FALSE(world.set_goal(row));
        row.resolved = now;
        CHECK(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Office, now);
        row.resolved = now;  // a date of an active goal
        CHECK_FALSE(world.set_goal(row));
        row = goal_row(kSecondarySlot, Goal::Score, now);
        row.streak = 2;
        CHECK(world.set_goal(row));
        pat::test::require_valid(world);
    }
    SUBCASE("a failed goal does not block its twin and a change is noted") {
        GoalRow failed = goal_row(kSecondarySlot, Goal::Office, now);
        failed.state = GoalState::Failed;
        failed.resolved = now;
        REQUIRE(world.set_goal(failed));
        CHECK(world.set_goal(goal_row(kPrimarySlot, Goal::Office, now)));
        pat::test::require_valid(world);
    }
    SUBCASE("changes of the goal") {
        CHECK(world.note_goal_change(now, true));
        CHECK(world.game().setup.goal_changes == 1);
        CHECK(world.game().setup.last_goal_change == now);
        CHECK_FALSE(world.note_goal_change(now - 1, false));  // not back in time
        CHECK_FALSE(world.note_goal_change(now + 1, false));  // not in the future
        CHECK(world.note_goal_change(now, false));            // free: only the lock moves
        CHECK(world.game().setup.goal_changes == 1);
        for (int i = 0; i < 254; ++i) {
            REQUIRE(world.note_goal_change(now, true));
        }
        CHECK(world.game().setup.goal_changes == kMaxGoalChanges);
        CHECK_FALSE(world.note_goal_change(now, true));
        CHECK(world.note_goal_change(now, false));
        pat::test::require_valid(world);
    }
}

TEST_CASE("game: the end of the game and the sandbox") {
    Fixture f;
    World& world = f.world;
    REQUIRE(world.create_game(setup_for(0), Goal::Survive));
    f.advance(100);
    const Date now = world.today();

    SUBCASE("won, then the end of time, then the sandbox") {
        CHECK_FALSE(world.end_game(GameStatus::Won, EndReason::TimeUp, now));  // a wrong reason
        CHECK_FALSE(world.end_game(GameStatus::Won, EndReason::GoalReached, now + 1));
        CHECK_FALSE(world.end_game(GameStatus::Lost, EndReason::Extinction, now));  // the house lives
        REQUIRE(world.end_game(GameStatus::Won, EndReason::GoalReached, now));
        CHECK(world.game().setup.won_date == now);
        CHECK((world.game().setup.flags & kGameWasWon) != 0);
        CHECK_FALSE(world.end_game(GameStatus::Won, EndReason::GoalReached, now));  // once
        f.advance(10);
        REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));
        CHECK(world.game().setup.won_date == now);  // the win stays
        CHECK(world.game().setup.end_date == world.today());
        CHECK_FALSE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, now));  // not back in time
        CHECK_FALSE(world.enter_sandbox());  // the primary goal is not the sandbox one
        REQUIRE(world.set_goal(goal_row(kPrimarySlot, Goal::Sandbox, world.today())));
        REQUIRE(world.enter_sandbox());
        CHECK(game_status(world) == GameStatus::Sandbox);
        CHECK(world.game().setup.end_reason == EndReason::TimeUp);
        CHECK_FALSE(world.set_goal(goal_row(kPrimarySlot, Goal::Survive, world.today())));  // GS-5
        CHECK_FALSE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));
        CHECK_FALSE(world.enter_sandbox());
        pat::test::require_valid(world);
    }
    SUBCASE("the end of time without a win and a sandbox from the start") {
        REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, now));
        CHECK(world.game().setup.won_date == kNoDate);
        pat::test::require_valid(world);
    }
    SUBCASE("a sandbox of a running game") {
        REQUIRE(world.set_goal(goal_row(kPrimarySlot, Goal::Sandbox, now)));
        REQUIRE(world.enter_sandbox());
        CHECK(world.game().setup.end_reason == EndReason::None);
        CHECK(world.game().setup.end_date == kNoDate);
        pat::test::require_valid(world);
    }
    SUBCASE("summary flag") {
        REQUIRE(world.set_game_summary_shown(true));
        CHECK((world.game().setup.flags & kGameSummaryShown) != 0);
        REQUIRE(world.set_game_summary_shown(false));
        CHECK(world.game().setup.flags == 0);
    }
}

TEST_CASE("game: a house that dies out loses the game and the game then takes no change") {
    Fixture f;
    World& world = f.world;
    REQUIRE(world.create_game(setup_for(kLone), Goal::Survive));
    f.advance(50);
    const Date now = world.today();
    CHECK_FALSE(world.end_game(GameStatus::Lost, EndReason::Extinction, now));  // still alive
    REQUIRE(world.die(f.lone, CauseOfDeath::Illness));
    pat::test::require_valid(world);  // Running with a dead house is valid until game.end reacts
    REQUIRE(world.end_game(GameStatus::Lost, EndReason::Extinction, now));
    CHECK(game_status(world) == GameStatus::Lost);
    pat::test::require_valid(world);
    CHECK_FALSE(world.set_goal(goal_row(kSecondarySlot, Goal::Office, now)));
    CHECK_FALSE(world.note_goal_change(now, true));
    CHECK(world.append_key_decision(decision(now, 5)).outcome == DecisionOutcome::Refused);
    CHECK_FALSE(world.set_score_snapshot({1703, DynastyId(0), 1}));
    CHECK_FALSE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, now));
    CHECK_FALSE(world.enter_sandbox());
    CHECK(world.set_game_summary_shown(true));  // the summary is still shown
}

TEST_CASE("game: key decisions fill, evict by weight and complete once") {
    Fixture f;
    World& world = f.world;
    REQUIRE(world.create_game(setup_for(0), Goal::Survive));

    DecisionAppend first = world.append_key_decision(decision(start_day(), 5));
    CHECK(first.outcome == DecisionOutcome::Stored);
    CHECK(first.seq == 1);
    CHECK(world.game().setup.next_decision_seq == 2);
    REQUIRE(world.find_key_decision(1) != nullptr);

    SUBCASE("refused rows consume nothing") {
        KeyDecision row = decision(start_day(), 5);
        row.weight = 0;
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 10);
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 5, 0);  // no tag
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day() + 1, 5);  // in the future
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day() - 1, 5);  // before the game
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 5);
        row.after_due = start_day() - 1;
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 5);
        row.before.score = -1;
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 5);
        row.flags = kDecisionAfterFilled;  // "after" is filled later
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        row = decision(start_day(), 5);
        row.after.members = 1;
        CHECK(world.append_key_decision(row).outcome == DecisionOutcome::Refused);
        CHECK(world.game().setup.next_decision_seq == 2);
        CHECK(world.game().decisions.size() == 1);
    }
    SUBCASE("time only moves forward") {
        f.advance(30);
        REQUIRE(world.append_key_decision(decision(world.today(), 5)).outcome == DecisionOutcome::Stored);
        CHECK(world.append_key_decision(decision(start_day(), 5)).outcome == DecisionOutcome::Refused);
    }
    SUBCASE("completion") {
        DecisionSnapshot after;
        after.score = 120;
        after.members = 5;
        CHECK_FALSE(world.complete_key_decision(1, after));  // not due yet
        CHECK_FALSE(world.complete_key_decision(7, after));  // unknown
        f.advance(366);
        after.score = -1;
        CHECK_FALSE(world.complete_key_decision(1, after));
        after.score = 120;
        REQUIRE(world.complete_key_decision(1, after));
        CHECK(world.find_key_decision(1)->after == after);
        CHECK((world.find_key_decision(1)->flags & kDecisionAfterFilled) != 0);
        CHECK_FALSE(world.complete_key_decision(1, after));  // once
        pat::test::require_valid(world);
    }
    SUBCASE("a full ring: the lightest, the oldest of them, leaves") {
        // weights 2..9 repeating: seq 2..64 follow seq 1 (weight 5)
        for (std::uint32_t i = 2; i <= kMaxKeyDecisions; ++i) {
            const std::uint8_t weight = static_cast<std::uint8_t>(2 + (i % 8));
            REQUIRE(world.append_key_decision(decision(start_day(), weight)).outcome ==
                    DecisionOutcome::Stored);
        }
        REQUIRE(world.game().decisions.size() == kMaxKeyDecisions);
        // the lightest are weight 2: seq 8, 16, ... (i % 8 == 0); the oldest is seq 8
        DecisionAppend heavy = world.append_key_decision(decision(start_day(), 9));
        CHECK(heavy.outcome == DecisionOutcome::Evicted);
        CHECK(heavy.evicted == 8);
        CHECK(heavy.seq == 65);
        CHECK(world.find_key_decision(8) == nullptr);
        CHECK(world.game().decisions.size() == kMaxKeyDecisions);
        CHECK(world.game().setup.next_decision_seq == 66);
        // lighter than every row: dropped, no seq consumed
        std::uint8_t lightest = 9;
        for (const KeyDecision& row : world.game().decisions) {
            lightest = std::min(lightest, row.weight);
        }
        CHECK(lightest == 2);
        DecisionAppend light = world.append_key_decision(decision(start_day(), 1));
        CHECK(light.outcome == DecisionOutcome::Dropped);
        CHECK(world.game().setup.next_decision_seq == 66);
        // equal to the lightest: it replaces the oldest of them
        DecisionAppend equal = world.append_key_decision(decision(start_day(), 2));
        CHECK(equal.outcome == DecisionOutcome::Evicted);
        CHECK(equal.evicted == 16);
        pat::test::require_valid(world);
    }
}

TEST_CASE("game: score snapshots") {
    Fixture f;
    World& world = f.world;
    REQUIRE(world.create_game(setup_for(0), Goal::Score));
    REQUIRE(world.set_score_snapshot({1703, DynastyId(1), 40}));
    REQUIRE(world.set_score_snapshot({1703, DynastyId(0), 50}));
    CHECK(world.game().scores.front().dynasty == DynastyId(0));       // by (year, dynasty)
    CHECK_FALSE(world.set_score_snapshot({1704, DynastyId(0), 50}));  // the year has not come
    CHECK_FALSE(world.set_score_snapshot({1702, DynastyId(0), 50}));  // before the game
    CHECK_FALSE(world.set_score_snapshot({1703, DynastyId(0), -1}));
    CHECK_FALSE(world.set_score_snapshot({1703, DynastyId(9), 1}));
    f.advance(366);
    REQUIRE(world.set_score_snapshot({1704, DynastyId(0), 60}));
    REQUIRE(world.set_score_snapshot({1703, DynastyId(0), 55}));  // a replacement
    CHECK(world.game().scores.size() == 3);
    REQUIRE(world.find_score_snapshot(1703, DynastyId(0)) != nullptr);
    CHECK(world.find_score_snapshot(1703, DynastyId(0))->score == 55);
    CHECK(world.find_score_snapshot(1705, DynastyId(0)) == nullptr);
    pat::test::require_valid(world);
}

TEST_CASE("game: random sequences of writes agree with a simplified model") {
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        CAPTURE(seed);
        Fixture f;
        World& world = f.world;
        REQUIRE(world.create_game(setup_for(kLone), Goal::Survive));
        // The model: what the spec of section 6 says, computed apart from World.
        State model = world.game();
        bool lone_dead = false;
        pat::core::Pcg32 rng(seed, 1703);
        const auto pick = [&rng](std::uint32_t n) { return rng.next_u32() % n; };
        const auto open = [&] { return model.setup.status != GameStatus::Lost; };
        const auto today = [&] { return world.today(); };

        for (int step = 0; step < 600; ++step) {
            switch (pick(10)) {
                case 0: {  // a goal
                    GoalRow row = goal_row(static_cast<std::uint8_t>(pick(2)),
                                           static_cast<Goal>(1 + pick(5)),
                                           today() - static_cast<int>(pick(3)));
                    if (pick(3) == 0) {
                        row.state = static_cast<GoalState>(1 + pick(3));
                        row.resolved = today() - static_cast<int>(pick(2));
                    }
                    if (pick(4) == 0) {
                        row.progress_ppm = pick(1'000'001);
                    }
                    if ((row.goal == Goal::Office || row.goal == Goal::Throne) && pick(2) == 0) {
                        row.hold_since = row.chosen + static_cast<int>(pick(2));
                    }
                    if (row.goal == Goal::Score) {
                        row.streak = static_cast<std::uint8_t>(pick(3));
                    }
                    const Date start = model.setup.start_date;
                    const GoalRow* other = nullptr;
                    for (const GoalRow& g : model.goals) {
                        if (g.slot != row.slot) {
                            other = &g;
                        }
                    }
                    const bool active = row.state == GoalState::Active;
                    bool ok = open() && row.chosen >= start && row.chosen <= today();
                    ok = ok && (row.hold_since == kNoDate ||
                                (row.hold_since >= row.chosen && row.hold_since <= today()));
                    ok = ok && (active ? row.resolved == kNoDate
                                       : (row.resolved >= row.chosen && row.resolved <= today()));
                    if (row.goal == Goal::Sandbox) {
                        ok = ok && row.slot == kPrimarySlot && active && row.progress_ppm == 0;
                    }
                    if (other != nullptr && other->state == GoalState::Active && active &&
                        other->goal == row.goal) {
                        ok = false;
                    }
                    if (model.setup.status == GameStatus::Sandbox && row.slot == kPrimarySlot &&
                        row.goal != Goal::Sandbox) {
                        ok = false;
                    }
                    REQUIRE(world.set_goal(row) == ok);
                    if (ok) {
                        std::erase_if(model.goals, [&](const GoalRow& g) { return g.slot == row.slot; });
                        model.goals.push_back(row);
                        std::ranges::sort(model.goals, {}, &GoalRow::slot);
                    }
                    break;
                }
                case 1: {  // a change of the goal
                    const Date when = model.setup.last_goal_change + static_cast<int>(pick(3)) - 1;
                    const bool paid = pick(2) == 0;
                    const bool ok = open() && when >= model.setup.last_goal_change && when <= today();
                    REQUIRE(world.note_goal_change(when, paid) == ok);
                    if (ok) {
                        model.setup.last_goal_change = when;
                        model.setup.goal_changes =
                            static_cast<std::uint8_t>(model.setup.goal_changes + (paid ? 1 : 0));
                    }
                    break;
                }
                case 2: {  // a key decision
                    KeyDecision row = decision(today(), static_cast<std::uint8_t>(pick(10)));
                    const DecisionAppend result = world.append_key_decision(row);
                    const bool ok = open() && row.weight >= 1;
                    if (!ok) {
                        REQUIRE(result.outcome == DecisionOutcome::Refused);
                        break;
                    }
                    row.seq = model.setup.next_decision_seq;
                    if (model.decisions.size() == kMaxKeyDecisions) {
                        std::size_t victim = 0;
                        for (std::size_t i = 1; i < model.decisions.size(); ++i) {
                            if (model.decisions[i].weight < model.decisions[victim].weight) {
                                victim = i;
                            }
                        }
                        if (row.weight < model.decisions[victim].weight) {
                            REQUIRE(result.outcome == DecisionOutcome::Dropped);
                            break;
                        }
                        REQUIRE(result.outcome == DecisionOutcome::Evicted);
                        REQUIRE(result.evicted == model.decisions[victim].seq);
                        model.decisions.erase(model.decisions.begin() + static_cast<std::ptrdiff_t>(victim));
                    } else {
                        REQUIRE(result.outcome == DecisionOutcome::Stored);
                    }
                    REQUIRE(result.seq == row.seq);
                    model.decisions.push_back(row);
                    ++model.setup.next_decision_seq;
                    break;
                }
                case 3: {  // the "after" of a decision
                    const std::uint32_t seq = 1 + pick(model.setup.next_decision_seq + 1);
                    DecisionSnapshot after;
                    after.score = static_cast<std::int32_t>(pick(500));
                    after.members = static_cast<std::uint16_t>(pick(9));
                    auto it = std::ranges::find(model.decisions, seq, &KeyDecision::seq);
                    const bool ok = open() && it != model.decisions.end() &&
                                    (it->flags & kDecisionAfterFilled) == 0 && it->after_due <= today();
                    REQUIRE(world.complete_key_decision(seq, after) == ok);
                    if (ok) {
                        it->after = after;
                        it->flags = kDecisionAfterFilled;
                    }
                    break;
                }
                case 4: {  // a score snapshot
                    ScoreRow row;
                    row.year = static_cast<std::int16_t>(
                        1702 + pick(static_cast<std::uint32_t>(today().year() - 1701)));
                    row.dynasty = DynastyId(pick(4));
                    row.score = static_cast<std::int32_t>(pick(900));
                    const bool ok = open() && row.year >= 1703;
                    REQUIRE(world.set_score_snapshot(row) == ok);
                    if (ok) {
                        std::erase_if(model.scores, [&](const ScoreRow& s) {
                            return s.year == row.year && s.dynasty == row.dynasty;
                        });
                        model.scores.push_back(row);
                        std::ranges::sort(model.scores, [](const ScoreRow& a, const ScoreRow& b) {
                            return a.year != b.year ? a.year < b.year : a.dynasty < b.dynasty;
                        });
                    }
                    break;
                }
                case 5:  // time
                    f.advance(static_cast<int>(1 + pick(120)));
                    break;
                case 6: {                                                            // the end of the game
                    const GameStatus status = static_cast<GameStatus>(2 + pick(3));  // Won, Lost, TimeUp
                    const EndReason reason = status == GameStatus::Won    ? EndReason::GoalReached
                                             : status == GameStatus::Lost ? EndReason::Extinction
                                                                          : EndReason::TimeUp;
                    const GameStatus now_status = model.setup.status;
                    bool ok = open();
                    if (status == GameStatus::Won) {
                        ok = ok && now_status == GameStatus::Running;
                    } else if (status == GameStatus::TimeUp) {
                        ok = ok && (now_status == GameStatus::Running || now_status == GameStatus::Won);
                    } else {
                        ok = ok && lone_dead;
                    }
                    REQUIRE(world.end_game(status, reason, today()) == ok);
                    if (ok) {
                        model.setup.status = status;
                        model.setup.end_reason = reason;
                        model.setup.end_date = today();
                        if (status == GameStatus::Won) {
                            model.setup.won_date = today();
                            model.setup.flags |= kGameWasWon;
                        }
                    }
                    break;
                }
                case 7: {  // the sandbox
                    const GoalRow* primary = nullptr;
                    for (const GoalRow& g : model.goals) {
                        if (g.slot == kPrimarySlot) {
                            primary = &g;
                        }
                    }
                    const bool ok = open() && model.setup.status != GameStatus::Sandbox &&
                                    primary != nullptr && primary->goal == Goal::Sandbox &&
                                    primary->state == GoalState::Active;
                    REQUIRE(world.enter_sandbox() == ok);
                    if (ok) {
                        model.setup.status = GameStatus::Sandbox;
                    }
                    break;
                }
                case 8: {  // the summary flag
                    const bool shown = pick(2) == 0;
                    REQUIRE(world.set_game_summary_shown(shown));
                    model.setup.flags =
                        shown ? static_cast<std::uint8_t>(model.setup.flags | kGameSummaryShown)
                              : static_cast<std::uint8_t>(model.setup.flags & ~kGameSummaryShown);
                    break;
                }
                default:
                    if (!lone_dead && pick(25) == 0) {
                        REQUIRE(world.die(f.lone, CauseOfDeath::Illness));
                        lone_dead = true;
                    }
                    break;
            }
            REQUIRE(world.game() == model);
            const auto problems = world.check_invariants();
            REQUIRE_MESSAGE(problems.empty(), (problems.empty() ? "" : problems.front()));
        }
    }
}
