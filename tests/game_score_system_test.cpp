#include "pat/content/session_assembly.hpp"
#include "pat/sim/game/score_system.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <utility>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;
using pat::core::StringId;

namespace {

World score_world(Date date, bool started = true, std::size_t houses = 3) {
    World world(date, 7);
    REQUIRE(world.enable_dynasty_mode());
    for (std::size_t i = 0; i < houses; ++i) {
        (void)world.create_dynasty(StringId(static_cast<std::uint32_t>(i + 1)));
    }
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1680, 1, 1);
    const auto head = world.create_character(init);
    REQUIRE(head.valid());
    REQUIRE(world.set_dynasty_head(DynastyId(0), head));
    if (started) {
        pat::test::start_game(world, DynastyId(0));
    }
    return world;
}

Simulation score_simulation(World world, std::vector<DynastyId> scored = {}) {
    Simulation simulation(std::move(world));
    simulation.add_system(make_score_system(GameRules{}, std::move(scored)));
    return simulation;
}

void advance_to(Simulation& simulation, Date target) {
    while (simulation.world().today() < target) {
        (void)simulation.tick();
    }
}

}  // namespace

TEST_CASE("game score system: assembled sessions apply configured weights to the roster and player") {
    auto content = pat::content::SessionContent::dynasty();
    content.scored = {DynastyId(1)};
    content.game_rules.living = 71;
    auto session = pat::content::assemble_session(content, score_world(Date::from_ymd(1703, 12, 31)));
    (void)session.tick();
    const auto& world = session.world();
    REQUIRE(world.game().scores.size() == 2);
    for (const auto house : {DynastyId(0), DynastyId(1)}) {
        const auto* snapshot = world.find_score_snapshot(1704, house);
        REQUIRE(snapshot != nullptr);
        CHECK(snapshot->score == dynasty_score(world, content.game_rules, house).total());
    }
    CHECK(world.find_score_snapshot(1704, DynastyId(2)) == nullptr);
}

TEST_CASE("game score system: annual cadence adds the player once and preserves row order") {
    auto world = score_world(Date::from_ymd(1703, 12, 30));
    (void)world.add_influence(DynastyId(2), 30000, InfluenceReason::Scenario);
    auto simulation = score_simulation(
        std::move(world), {DynastyId(2), DynastyId(0), DynastyId(2), DynastyId{}, DynastyId(999)});
    CHECK(simulation.world().game().scores.empty());
    const auto& december = simulation.tick();
    REQUIRE(december.systems.size() == 1);
    CHECK(december.systems[0].name == "game.score");
    CHECK(december.systems[0].cadence == Cadence::Yearly);
    CHECK_FALSE(december.systems[0].ran);
    CHECK(simulation.world().game().scores.empty());
    const auto& january = simulation.tick();
    CHECK(january.systems[0].ran);
    const auto rows = simulation.world().game().scores;
    REQUIRE(rows.size() == 2);
    CHECK(rows[0] == ScoreRow{1704, DynastyId(0), 20});
    CHECK(rows[1] == ScoreRow{1704, DynastyId(2), 310});
    (void)simulation.tick();
    CHECK(simulation.world().game().scores == rows);
    pat::test::require_valid(simulation.world());
}

TEST_CASE("game score system: new-game flow can write the initial 1703 snapshot explicitly") {
    auto world = score_world(Date::from_ymd(1703, 1, 1));
    REQUIRE(record_annual_scores(world, GameRules{}, {}));
    REQUIRE(world.game().scores.size() == 1);
    CHECK(world.game().scores[0] == ScoreRow{1703, DynastyId(0), 20});
    auto simulation = score_simulation(std::move(world));
    (void)simulation.tick();
    CHECK(simulation.world().game().scores.size() == 1);
    advance_to(simulation, Date::from_ymd(1704, 1, 1));
    REQUIRE(simulation.world().game().scores.size() == 2);
    CHECK(simulation.world().game().scores[1] == ScoreRow{1704, DynastyId(0), 20});
}

TEST_CASE("game score system: a player outside the scenario list is an additional scored house") {
    auto world = score_world(Date::from_ymd(1703, 12, 31), true, kMaxScoredHouses);
    std::vector<DynastyId> scored;
    for (std::uint32_t i = 1; i < kMaxScoredHouses; ++i) {
        scored.emplace_back(i);
    }
    auto simulation = score_simulation(std::move(world), std::move(scored));
    (void)simulation.tick();
    REQUIRE(simulation.world().game().scores.size() == kMaxScoredHouses);
    REQUIRE(simulation.world().find_score_snapshot(1704, DynastyId(0)) != nullptr);
    CHECK(simulation.world().find_score_snapshot(1704, DynastyId(0))->score == 20);
}

TEST_CASE("game score system: installation on January 1 does not invent an initial snapshot") {
    auto simulation = score_simulation(score_world(Date::from_ymd(1703, 1, 1)));
    CHECK(simulation.world().game().scores.empty());
    (void)simulation.tick();
    CHECK(simulation.world().game().scores.empty());
    advance_to(simulation, Date::from_ymd(1704, 1, 1));
    REQUIRE(simulation.world().game().scores.size() == 1);
    CHECK(simulation.world().game().scores[0].year == 1704);
}

TEST_CASE("game score system: no game and inactive statuses leave history untouched") {
    auto world = score_world(Date::from_ymd(1703, 12, 31));
    SUBCASE("observer") {
        world = score_world(world.today(), false);
    }
    SUBCASE("won") {
        REQUIRE(world.end_game(GameStatus::Won, EndReason::GoalReached, world.today()));
    }
    SUBCASE("time is up") {
        REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));
    }
    SUBCASE("extinction") {
        REQUIRE(world.die(world.dynasties().head[0], CauseOfDeath::Illness));
        REQUIRE(world.end_game(GameStatus::Lost, EndReason::Extinction, world.today()));
    }
    SUBCASE("sandbox") {
        GoalRow sandbox;
        sandbox.goal = Goal::Sandbox;
        sandbox.chosen = world.today();
        REQUIRE(world.set_goal(sandbox));
        REQUIRE(world.enter_sandbox());
    }
    auto simulation = score_simulation(std::move(world), {DynastyId(1)});
    (void)simulation.tick();
    CHECK(simulation.world().game().scores.empty());
    auto copy = simulation.world();
    const auto before = copy.compute_hash();
    CHECK_FALSE(record_annual_scores(copy, GameRules{}, {}));
    CHECK(copy.compute_hash() == before);
    pat::test::require_valid(simulation.world());
}

TEST_CASE("game score system: the calendar window includes 1780 and excludes other days") {
    auto early = score_world(Date::from_ymd(1702, 1, 1));
    CHECK_FALSE(record_annual_scores(early, GameRules{}, {}));
    auto last = score_world(Date::from_ymd(1780, 1, 1));
    REQUIRE(record_annual_scores(last, GameRules{}, {}));
    CHECK(last.game().scores[0].year == 1780);
    auto off_day = score_world(Date::from_ymd(1703, 2, 1));
    CHECK_FALSE(record_annual_scores(off_day, GameRules{}, {}));
    auto after = score_simulation(score_world(Date::from_ymd(1780, 12, 31)));
    (void)after.tick();
    CHECK(after.world().game().scores.empty());
}

TEST_CASE("game score system: capacity is checked for the entire missing batch") {
    auto world = score_world(Date::from_ymd(1703, 1, 1), true, kMaxScoreRows + 1);
    for (std::size_t i = 0; i < kMaxScoreRows - 1; ++i) {
        REQUIRE(world.set_score_snapshot({1703, DynastyId(static_cast<std::uint32_t>(i)), 777}));
    }
    const DynastyId first(static_cast<std::uint32_t>(kMaxScoreRows - 1));
    const DynastyId second(static_cast<std::uint32_t>(kMaxScoreRows));
    const std::array too_many{first, second};
    const auto before = world.compute_hash();
    CHECK_FALSE(record_annual_scores(world, GameRules{}, too_many));
    CHECK(world.compute_hash() == before);
    CHECK(world.find_score_snapshot(1703, first) == nullptr);
    CHECK(world.find_score_snapshot(1703, second) == nullptr);
    const std::array fitting{first};
    REQUIRE(record_annual_scores(world, GameRules{}, fitting));
    REQUIRE(world.game().scores.size() == kMaxScoreRows);
    CHECK(world.find_score_snapshot(1703, DynastyId(0))->score == 777);
    const auto full = world.compute_hash();
    CHECK(record_annual_scores(world, GameRules{}, fitting));
    CHECK(world.compute_hash() == full);
    CHECK_FALSE(record_annual_scores(world, GameRules{}, too_many));
    CHECK(world.compute_hash() == full);
}

TEST_CASE("game score system: save restore preserves historical rows and resumes annual snapshots") {
    auto original = score_simulation(score_world(Date::from_ymd(1703, 12, 31)), {DynastyId(1)});
    (void)original.tick();
    const auto bytes = serialize_save(original.world(), original.pending_internal());
    auto loaded = deserialize_save(bytes);
    REQUIRE(loaded.has_value());
    auto resumed = score_simulation(score_world(Date::from_ymd(1703, 1, 1)), {DynastyId(1)});
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    CHECK(resumed.world().compute_hash() == original.world().compute_hash());
    const auto history = resumed.world().game().scores;
    auto changed = resumed.world();
    changed.add_honor(DynastyId(0), 100);
    const std::array scored{DynastyId(1)};
    REQUIRE(record_annual_scores(changed, GameRules{}, scored));
    CHECK(changed.game().scores == history);
    advance_to(original, Date::from_ymd(1705, 1, 1));
    advance_to(resumed, Date::from_ymd(1705, 1, 1));
    CHECK(resumed.world().compute_hash() == original.world().compute_hash());
    REQUIRE(resumed.world().game().scores.size() == 4);
    CHECK(resumed.world().find_score_snapshot(1704, DynastyId(0))->score == 20);
    CHECK(resumed.world().find_score_snapshot(1705, DynastyId(0))->score == 20);
    pat::test::require_valid(resumed.world());
}
