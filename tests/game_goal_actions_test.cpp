#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>

using namespace pat::sim;
using namespace pat::sim::events;

TEST_CASE("game goal actions: persisted progress is baselined and accepted commands produce hooks") {
    const auto today = Date::from_ymd(1703, 1, 1);
    World world(today, 1703);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId(100));
    CharacterInit person;
    person.dynasty = house;
    person.sex = Sex::Male;
    person.birth_date = Date::from_ymd(1670, 1, 1);
    REQUIRE(world.create_character(person).valid());
    game::Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = today;
    setup.player = house;
    REQUIRE(world.create_game(setup, game::Goal::Survive));
    auto set = std::make_shared<EventSet>();
    Dispatcher dispatcher(set, Catalog::engine());
    dispatcher.run(world, {});
    auto row = *world.find_goal(0);
    row.progress_ppm = 250'000;
    REQUIRE(world.set_goal(row));
    dispatcher.run(world, {});
    const auto count = [&](std::uint16_t action_code) {
        std::size_t n = 0;
        for (const auto& occ : dispatcher.occurrences()) {
            n += occ.action == action_code;
        }
        return n;
    };
    CHECK(count(action::kGoalProgress) == 1);
    dispatcher.run(world, {});
    CHECK(count(action::kGoalProgress) == 0);
    dispatcher.rebaseline(world);
    dispatcher.run(world, {});
    CHECK(count(action::kGoalProgress) == 0);
    const std::array<LoggedCommand, 5> log{{
        {today, CommandSource::External, Rejection::None, {house, cmd::SetGoal{1, game::Goal::Office}}},
        {today,
         CommandSource::External,
         Rejection::InvalidState,
         {house, cmd::ChangeGoal{1, game::Goal::Score}}},
        {today,
         CommandSource::Internal,
         Rejection::None,
         {house, cmd::ResolveGoal{0, game::GoalState::Done}}},
        {today,
         CommandSource::Internal,
         Rejection::InvalidState,
         {house, cmd::ResolveGoal{0, game::GoalState::Done}}},
        {today,
         CommandSource::Internal,
         Rejection::None,
         {house, cmd::EndGame{game::GameStatus::Won, game::EndReason::GoalReached}}},
    }};
    dispatcher.run(world, log);
    CHECK(count(action::kGoalChanged) == 1);
    CHECK(count(action::kGoalResolved) == 1);
    CHECK(count(action::kGoalCompleted) == 1);
    CHECK(count(action::kGameEnd) == 1);
}
