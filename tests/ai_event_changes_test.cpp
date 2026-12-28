#include "pat/sim/command_changes.hpp"
#include "pat/sim/command_log.hpp"

#include <array>
#include <initializer_list>
#include <span>
#include <vector>

#include "ai_fixture.hpp"

using namespace pat::sim;

namespace {

constexpr DynastyId kHouse{0};
using Goal = ai::GoalKind;

struct Scene : pat::test::dynasty_ai::Fixture {
    CommandLog log;
    CommandChanges changes;

    Scene() {
        enable();
        execute({{}, cmd::ConfigureAgent{kHouse, ai::AgentKind::Dynasty, HouseAiMode::Agent, 3}});
    }

    cmd::AgentDeliberated pass(std::initializer_list<Goal> selected) const {
        cmd::AgentDeliberated result;
        result.dynasty = kHouse;
        result.next_due = world.today() + 7;
        result.ap_month = world.today();
        for (const auto kind : selected) {
            ai::Goal row;
            row.dynasty = kHouse;
            row.goal = kind;
            row.flags = ai::kGoalCurrent;
            row.held_since = world.today();
            result.goals.push_back(row);
        }
        return result;
    }

    ApplyStats process(std::span<const Command> commands) {
        return process_commands(
            world, commands, CommandSource::Internal, log, content(), nullptr, nullptr, &changes);
    }
};

void check_change(const AiChange& change,
                  std::size_t command,
                  std::uint8_t previous,
                  std::uint8_t current,
                  CharacterId head = {}) {
    CHECK(change.command_index == command);
    CHECK(change.dynasty == kHouse);
    CHECK(change.head == head);
    CHECK(change.previous == previous);
    CHECK(change.current == current);
}

}  // namespace

TEST_CASE("ai event changes: each new current goal uses the preceding command state") {
    Scene s;
    const std::vector<Command> commands{
        {{}, s.pass({Goal::GainOffice, Goal::SecureLine})},
        {{}, s.pass({Goal::GainOffice, Goal::SecureLine})},
        {{}, s.pass({Goal::GainOffice, Goal::GrowWealth})},
        {{}, s.pass({Goal::GainFavor, Goal::ProtectSelf})},
        {{}, s.pass({})},
        {{}, s.pass({Goal::KeepOrder})},
        {{}, s.pass({Goal::GainOffice, Goal::SecureLine})},
    };
    const auto stats = s.process(commands);
    CHECK(stats.applied == commands.size());
    CHECK(stats.rejected == 0);
    REQUIRE(s.changes.ai.size() == 8);
    check_change(s.changes.ai[0], 0, 0, 1);
    check_change(s.changes.ai[1], 0, 0, 2);
    check_change(s.changes.ai[2], 2, 2, 3);
    check_change(s.changes.ai[3], 3, 1, 4);
    check_change(s.changes.ai[4], 3, 3, 5);
    check_change(s.changes.ai[5], 5, 0, 7);
    check_change(s.changes.ai[6], 6, 7, 1);
    check_change(s.changes.ai[7], 6, 0, 2);
}

TEST_CASE("ai event changes: commitment utility logs and noncurrent goals do not change selection") {
    Scene s;
    auto initial = s.pass({Goal::GainOffice, Goal::SecureLine});
    initial.commit_goal = 1;
    initial.commit_object = ai::object_key(ai::ObjKind::Person, 0);
    initial.commit_since = s.world.today();
    initial.goals[0].flags |= ai::kGoalCommitted;
    s.execute({{}, initial});

    auto updated = s.pass({Goal::GainOffice, Goal::SecureLine});
    updated.goals[0].utility = 10;
    updated.goals[1].utility = 900;
    ai::Goal inactive;
    inactive.dynasty = kHouse;
    inactive.goal = Goal::GrowWealth;
    inactive.utility = 1000;
    updated.goals.push_back(inactive);
    ai::LogEntry announced;
    announced.outcome = ai::Outcome::GoalChanged;
    announced.goal = static_cast<std::uint8_t>(Goal::GrowWealth);
    updated.log.push_back(announced);
    const std::array commands{
        Command{{}, updated},
        Command{{},
                cmd::ConfigureAgent{kHouse,
                                    ai::AgentKind::Dynasty,
                                    HouseAiMode::Agent,
                                    3,
                                    ai::Archetype::Ambitious,
                                    cmd::kResetAgent}},
    };
    const auto stats = s.process(commands);
    CHECK(stats.applied == 2);
    CHECK(stats.rejected == 0);
    CHECK(s.changes.ai.empty());
    CHECK(s.world.find_ai_agent(kHouse)->commit_goal == 0);
    CHECK(s.world.ai_goals_of(kHouse).empty());
}

TEST_CASE("ai event changes: tier metadata and rejection gaps retain tick-relative indices") {
    Scene s;
    s.log.append({s.world.today(), CommandSource::Internal, Rejection::None, {{}, cmd::SetAiOptions{}}});
    s.changes.begin = s.log.size();
    const std::array commands{
        Command{{}, cmd::SetAgentTier{kHouse, 1, s.world.today() + 30}},
        Command{{}, cmd::SetAgentTier{kHouse, 1, s.world.today() + 40, 16}},
        Command{{}, cmd::SetAgentTier{kHouse, 0}},
        Command{{}, cmd::SetAgentTier{kHouse, 2, s.world.today() + 60}},
        Command{{}, cmd::SetAgentTier{kHouse, 3}},
        Command{{}, cmd::SetAgentTier{kHouse, 3, kNoDate, 16}},
    };
    const auto stats = s.process(commands);
    CHECK(stats.applied == 5);
    CHECK(stats.rejected == 1);
    REQUIRE(s.changes.ai.size() == 3);
    check_change(s.changes.ai[0], 0, 3, 1);
    check_change(s.changes.ai[1], 3, 1, 2);
    check_change(s.changes.ai[2], 4, 2, 3);
}

TEST_CASE("ai event changes: archetypes retain boundary heads and ignore agent creation removal and reset") {
    Scene s;
    const auto configure = [](ai::Archetype archetype, std::uint8_t flags = 0) {
        return Command{
            {}, cmd::ConfigureAgent{kHouse, ai::AgentKind::Dynasty, HouseAiMode::Agent, 3, archetype, flags}};
    };
    auto metadata = configure(ai::Archetype::Steward);
    auto& configuration = std::get<cmd::ConfigureAgent>(metadata.payload);
    configuration.mode = HouseAiMode::Background;
    configuration.base_tier = 2;
    const std::array commands{
        configure(ai::Archetype::Steward),
        metadata,
        Command{{}, cmd::SetDynastyHead{kHouse, CharacterId(3)}},
        configure(ai::Archetype::Schemer),
        configure(ai::Archetype::Schemer, cmd::kRemoveAgent),
        configure(ai::Archetype::Loyalist),
        configure(ai::Archetype::Loyalist, cmd::kResetAgent),
        configure(static_cast<ai::Archetype>(0)),
    };
    const auto stats = s.process(commands);
    CHECK(stats.applied == 7);
    CHECK(stats.rejected == 1);
    REQUIRE(s.changes.ai.size() == 2);
    check_change(s.changes.ai[0], 0, 1, 3, CharacterId(0));
    check_change(s.changes.ai[1], 3, 3, 4, CharacterId(3));
}

TEST_CASE("ai event changes: rejected deliberation cannot publish a proposed goal") {
    Scene s;
    s.execute({{}, s.pass({Goal::GainOffice})});
    auto invalid = s.pass({Goal::GrowWealth});
    invalid.next_due = s.world.today() - 1;
    const auto reordered = s.pass({Goal::SecureLine, Goal::GainOffice});
    const std::array commands{Command{{}, invalid}, Command{{}, reordered}};
    const auto stats = s.process(commands);
    CHECK(stats.applied == 0);
    CHECK(stats.rejected == 2);
    CHECK(s.changes.ai.empty());
    REQUIRE(s.world.find_ai_goal(kHouse, Goal::GainOffice) != nullptr);
    CHECK((s.world.find_ai_goal(kHouse, Goal::GainOffice)->flags & ai::kGoalCurrent) != 0);
}
