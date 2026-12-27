#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/game/goal_commands.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

#include "game_goal_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;
using namespace pat::test::campaign;

namespace {

std::size_t end_count(const Simulation& simulation) {
    return static_cast<std::size_t>(
        std::ranges::count_if(simulation.command_log().entries(), [](const auto& entry) {
            return entry.accepted() && entry.source == CommandSource::Internal &&
                   std::holds_alternative<cmd::EndGame>(entry.command.payload);
        }));
}

std::shared_ptr<events::Dispatcher> observe_events(Simulation& simulation) {
    return install_event_systems(simulation, std::make_shared<events::EventSet>(), events::Catalog::engine());
}

void check_action(const events::Dispatcher& dispatcher, GameStatus status, EndReason reason) {
    const auto& actions = dispatcher.occurrences();
    REQUIRE(std::ranges::count(actions, events::action::kGameEnd, &events::Occurrence::action) == 1);
    const auto it = std::ranges::find(actions, events::action::kGameEnd, &events::Occurrence::action);
    CHECK(it->param == static_cast<int>(status) + 16 * static_cast<int>(reason));
}

}  // namespace

TEST_CASE("game end: loss of land, a new head and an extinct rival leave the player in the game") {
    auto initial = goal_world(Goal::Office, kDeadline);
    const auto estate = initial.create_province(pat::core::StringId(3), kPlayer, {});
    const auto head = initial.dynasties().head[kPlayer.index()];
    const auto other = initial.create_dynasty(pat::core::StringId(4));
    CharacterInit init;
    init.birth_date = Date::from_ymd(1703, 1, 1);
    init.dynasty = kPlayer;
    const auto successor = initial.create_character(init);
    REQUIRE(successor.valid());
    init.dynasty = other;
    const auto last = initial.create_character(init);
    REQUIRE(initial.set_dynasty_head(other, last));
    auto simulation = campaign_simulation(std::move(initial));
    const auto dispatcher = observe_events(simulation);
    REQUIRE(simulation.submit({kPlayer, cmd::SetProvinceOwner{estate, kRival}}));
    REQUIRE(simulation.submit({{}, cmd::Die{head, CauseOfDeath::Illness}}));
    REQUIRE(simulation.submit({{}, cmd::Die{last, CauseOfDeath::Illness}}));
    (void)simulation.tick();
    const auto& world = simulation.world();
    CHECK(world.provinces().owner[estate.index()] == kRival);
    CHECK(world.dynasties().head[kPlayer.index()] == successor);
    REQUIRE(world.dynasty_extinct(other));
    REQUIRE_FALSE(world.chronicle(other).empty());
    CHECK(world.chronicle(other).back().kind == ChronicleKind::Extinction);
    CHECK(game_status(world) == GameStatus::Running);
    CHECK(end_count(simulation) == 0);

    REQUIRE(simulation.submit({{}, cmd::Die{successor, CauseOfDeath::Accident}}));
    (void)simulation.tick();
    REQUIRE(game_status(world) == GameStatus::Lost);
    CHECK(world.game().setup.end_date == kDeadline + 2);
    CHECK(world.game().setup.end_reason == EndReason::Extinction);
    const auto history = world.chronicle(kPlayer);
    REQUIRE(std::ranges::count(history, ChronicleKind::Extinction, &ChronicleEntry::kind) == 1);
    CHECK(history.back().a == successor);
    CHECK(end_count(simulation) == 1);
    check_action(*dispatcher, GameStatus::Lost, EndReason::Extinction);
    (void)simulation.tick();
    CHECK(end_count(simulation) == 1);
    pat::test::require_valid(world);
}

TEST_CASE("game end: a choice accepted before extinction survives the last tick and the save") {
    GameRules rules;
    rules.goals.change_lock_months = 0;
    auto initial = goal_world(Goal::Office, kDeadline);
    const auto head = initial.dynasties().head[kPlayer.index()];
    auto simulation = campaign_simulation(std::move(initial), rules);
    const auto dispatcher = observe_events(simulation);
    REQUIRE(simulation.submit({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Throne}}));
    REQUIRE(simulation.submit({{}, cmd::Die{head, CauseOfDeath::Illness}}));
    const auto& tick = simulation.tick();
    CHECK(tick.external_commands.applied == 2);
    const auto& world = simulation.world();
    REQUIRE(game_status(world) == GameStatus::Lost);
    check_action(*dispatcher, GameStatus::Lost, EndReason::Extinction);
    REQUIRE(world.game().decisions.size() == 1);
    const auto& decision = world.game().decisions.front();
    CHECK(decision.tag == static_cast<std::uint16_t>(CommandType::ChangeGoal));
    CHECK(decision.option == static_cast<std::uint8_t>(Goal::Throne));
    CHECK(decision.date == world.game().setup.end_date);
    CHECK((decision.flags & kDecisionAfterFilled) == 0);
    auto saved = deserialize_save(serialize_save(world));
    REQUIRE(saved.has_value());
    CHECK(saved.value().world.game() == world.game());
    CHECK(saved.value().world.append_key_decision(decision).outcome == DecisionOutcome::Refused);

    (void)simulation.tick();
    CHECK_FALSE(world.accepts_decision_receipt(world.today()));
    CHECK(world.game().decisions == saved.value().world.game().decisions);
}

TEST_CASE("game end: a sandbox reports its deadline once and keeps running after restoration") {
    GameRules rules;
    rules.goals.end_date = kDeadline + 2;
    auto initial = goal_world(Goal::Sandbox, kDeadline);
    REQUIRE(initial.enter_sandbox());
    auto simulation = campaign_simulation(std::move(initial), rules);
    const auto dispatcher = observe_events(simulation);
    (void)simulation.tick();
    CHECK(end_count(simulation) == 0);
    (void)simulation.tick();
    const auto& world = simulation.world();
    CHECK(game_status(world) == GameStatus::Sandbox);
    CHECK((world.game().setup.flags & kGameSummaryShown) != 0);
    CHECK(world.game().setup.end_date == kNoDate);
    CHECK(end_count(simulation) == 1);
    check_action(*dispatcher, GameStatus::Sandbox, EndReason::TimeUp);

    auto restored = deserialize_save(serialize_save(world));
    REQUIRE(restored.has_value());
    auto resumed = campaign_simulation(goal_world(Goal::Sandbox, kDeadline), rules);
    resumed.restore_state(std::move(restored.value().world), std::move(restored.value().pending_internal));
    (void)resumed.tick();
    CHECK(game_status(resumed.world()) == GameStatus::Sandbox);
    CHECK(end_count(resumed) == 0);
    pat::test::require_valid(resumed.world());
}

TEST_CASE("game end: the primary goal can win on the last day before time up") {
    GameRules rules;
    rules.goals.end_date = kDeadline;
    auto simulation = campaign_simulation(goal_world(Goal::Survive), rules);
    const auto dispatcher = observe_events(simulation);
    (void)simulation.tick();
    CHECK(game_status(simulation.world()) == GameStatus::Won);
    CHECK(end_count(simulation) == 1);
    check_action(*dispatcher, GameStatus::Won, EndReason::GoalReached);
    REQUIRE(simulation.submit({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}}));
    (void)simulation.tick();
    CHECK(game_status(simulation.world()) == GameStatus::Sandbox);
    CHECK(end_count(simulation) == 1);
}

TEST_CASE("game end: trusted daily outcome must match the player and the scenario date") {
    GameRules rules;
    rules.goals.end_date = kDeadline;
    auto initial = goal_world(Goal::Office);
    CommandContent content;
    content.game_rules = &rules;
    content.goals_enabled = true;
    const Command defeat{{}, cmd::EndGame{GameStatus::Lost, EndReason::Extinction}};
    const Command timeout{{}, cmd::EndGame{GameStatus::TimeUp, EndReason::TimeUp}};
    content.goal_boundary = true;
    CHECK_FALSE(validate(initial, timeout, content).has_value());
    CHECK_FALSE(validate(initial, defeat, content).has_value());
    auto simulation = campaign_simulation(std::move(initial), rules);
    const auto dispatcher = observe_events(simulation);
    (void)simulation.tick();
    CHECK(game_status(simulation.world()) == GameStatus::TimeUp);
    CHECK_FALSE(validate(simulation.world(), timeout, content).has_value());
    CHECK(end_count(simulation) == 1);
    check_action(*dispatcher, GameStatus::TimeUp, EndReason::TimeUp);
    REQUIRE(simulation.submit({kPlayer, cmd::ChangeGoal{kPrimarySlot, Goal::Sandbox}}));
    (void)simulation.tick();
    CHECK(game_status(simulation.world()) == GameStatus::Sandbox);
    CHECK(end_count(simulation) == 1);
}
