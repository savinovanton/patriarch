// E17-T02: the AI tables of the World (docs/dev/ai-model.md sections 4, 5.2 and 14): storage API, bounds,
// referential integrity, the clean-up at a death and an extinction, the ascending walk, the structural
// invariants and the rule-dependent ai::check_ai_invariants(). Saving and hashing: E17-T03.

#include "pat/core/fixed.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/rules.hpp"
#include "pat/sim/ai/tables.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::ai;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

constexpr std::uint32_t kDynasties = 4;

Date start() {
    return Date::from_ymd(1707, 10, 9);
}

CharacterId person(World& world, std::uint32_t dynasty) {
    CharacterInit init;
    init.dynasty = DynastyId(dynasty);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

World make_world(std::uint32_t dynasties = kDynasties) {
    World world(start(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < dynasties; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        (void)person(world, i);  // a house without a member is extinct
    }
    for (std::uint32_t i = 0; i < kDynasties; ++i) {
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i % dynasties), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

World make_ai_world(std::uint32_t dynasties = kDynasties) {
    World world = make_world(dynasties);
    REQUIRE(world.enable_ai(Difficulty::Realistic, 0));
    return world;
}

Agent agent(std::uint32_t dynasty) {
    Agent row;
    row.dynasty = DynastyId(dynasty);
    row.due = start() + 7;
    return row;
}

Goal goal_row(std::uint32_t dynasty, GoalKind goal) {
    Goal row;
    row.dynasty = DynastyId(dynasty);
    row.goal = goal;
    row.utility = 400;
    row.flags = kGoalCurrent;
    row.held_since = start();
    return row;
}

Frame frame_row(std::uint32_t dynasty) {
    Frame row;
    row.dynasty = DynastyId(dynasty);
    row.started = start();
    row.pass_seed = 0xABCDEF;
    row.goals = {1, 2};
    row.planner = PlannerId::Dynasty;
    row.step = 3;
    return row;
}

Cooldown cooldown_row(std::uint32_t dynasty, GoalKind goal, std::uint64_t object, int days) {
    Cooldown row;
    row.dynasty = DynastyId(dynasty);
    row.goal = goal;
    row.object = object;
    row.until = start() + days;
    return row;
}

LogEntry log_row(std::uint32_t dynasty, int utility = 100) {
    LogEntry row;
    row.dynasty = DynastyId(dynasty);
    row.date = start();
    row.goal = 2;
    row.outcome = Outcome::Issued;
    row.reason = 7;
    row.tag = 66;
    row.object = object_key(ObjKind::Province, 1);
    row.utility = utility;
    row.top = {TopTerm{1, 300}, TopTerm{2, -50}, TopTerm{3, 10}};
    row.wu = 40;
    row.ap = 3;
    return row;
}

bool invariant_fails(const World& world, const std::string& prefix) {
    for (const std::string& problem : world.check_invariants()) {
        if (problem.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

std::vector<std::string> rule_problems(const World& world, const AiRules& rules = AiRules::defaults()) {
    return check_ai_invariants(world, rules);
}

}  // namespace

TEST_CASE("ai: a world without the AI has the default state and nothing to manage") {
    World world = make_world();
    CHECK(world.ai() == State{});
    CHECK_FALSE(world.ai_enabled());
    pat::test::require_valid(world);
    CHECK(rule_problems(world).empty());

    // Nothing can be written before the scenario enables the AI.
    CHECK_FALSE(world.set_ai_agent(agent(0)));
    CHECK_FALSE(world.set_ai_wu_carry(5));
    CHECK_FALSE(world.append_ai_log(log_row(0)).has_value());
    CHECK(world.ai() == State{});

    CHECK(house_ai_mode(world, DynastyId(0)) == HouseAiMode::None);
    CHECK_FALSE(is_ai_managed(world, DynastyId(0)));
    (void)world.advance_day();
    pat::test::require_valid(world);
}

TEST_CASE("ai: enabling and the options of the AI") {
    World world = make_world();
    CHECK_FALSE(world.enable_ai(static_cast<Difficulty>(0), 0));
    CHECK_FALSE(world.enable_ai(static_cast<Difficulty>(4), 0));
    CHECK_FALSE(world.enable_ai(Difficulty::Friendly, 0x80));  // an unknown flag
    CHECK_FALSE(world.ai_enabled());

    REQUIRE(world.enable_ai(Difficulty::Ruthless, kExplainFull));
    CHECK(world.ai_enabled());
    CHECK(world.ai().meta.difficulty == Difficulty::Ruthless);
    CHECK(world.ai().meta.flags == kExplainFull);
    CHECK(world.ai().meta.started_on == start());
    CHECK_FALSE(world.enable_ai(Difficulty::Friendly, 0));  // once
    pat::test::require_valid(world);

    REQUIRE(world.set_ai_options(Difficulty::Realistic, kAllowPlayerAutopilot));
    CHECK(world.ai().meta.difficulty == Difficulty::Realistic);
    CHECK_FALSE(world.set_ai_options(static_cast<Difficulty>(9), 0));
    CHECK_FALSE(world.set_ai_options(Difficulty::Realistic, 0x40));

    // The carried quota is a stock; the counters only grow.
    REQUIRE(world.set_ai_wu_carry(4000));
    REQUIRE(world.set_ai_wu_carry(0));
    REQUIRE(world.set_ai_counters(1, 2, 10, 3));
    REQUIRE(world.set_ai_counters(1, 2, 10, 3));
    CHECK_FALSE(world.set_ai_counters(0, 2, 10, 3));
    CHECK_FALSE(world.set_ai_counters(1, 1, 10, 3));
    CHECK_FALSE(world.set_ai_counters(1, 2, 9, 3));
    CHECK_FALSE(world.set_ai_counters(1, 2, 10, 2));
    CHECK_FALSE(world.set_ai_counters(1, 2, 3, 4));  // more partial passes than passes
    CHECK(world.ai().meta.passes == 10);
    pat::test::require_valid(world);

    // The autopilot of the player's house needs the flag as long as it stands.
    pat::test::start_game(world, DynastyId(1));
    Agent autopilot = agent(1);
    autopilot.mode = HouseAiMode::Autopilot;
    REQUIRE(world.set_ai_agent(autopilot));
    CHECK_FALSE(world.set_ai_options(Difficulty::Realistic, 0));
    REQUIRE(world.set_ai_options(Difficulty::Realistic, kAllowPlayerAutopilot | kExplainFull));
    pat::test::require_valid(world);
}

TEST_CASE("ai: agents, their modes and shapes") {
    World world = make_ai_world();

    REQUIRE(world.set_ai_agent(agent(2)));
    REQUIRE(world.set_ai_agent(agent(0)));
    REQUIRE(world.set_ai_agent(agent(3)));
    // Ascending by house whatever the order of insertion.
    REQUIRE(world.ai().agents.size() == 3);
    CHECK(world.ai().agents[0].dynasty == DynastyId(0));
    CHECK(world.ai().agents[1].dynasty == DynastyId(2));
    CHECK(world.ai().agents[2].dynasty == DynastyId(3));
    pat::test::require_valid(world);

    // One agent per house: a second write replaces.
    Agent changed = agent(2);
    changed.archetype = Archetype::Schemer;
    REQUIRE(world.set_ai_agent(changed));
    CHECK(world.ai().agents.size() == 3);
    CHECK(world.find_ai_agent(DynastyId(2))->archetype == Archetype::Schemer);
    CHECK(world.find_ai_agent(DynastyId(1)) == nullptr);

    // References and enumerations.
    Agent bad = agent(1);
    bad.dynasty = DynastyId(99);
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.kind = AgentKind::Church;  // forbidden in M1
    CHECK_FALSE(world.set_ai_agent(bad));
    bad.kind = AgentKind::None;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.mode = HouseAiMode::None;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.mode = HouseAiMode::Player;  // nobody plays yet
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.mode = HouseAiMode::Autopilot;  // without allow_player_autopilot
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.archetype = static_cast<Archetype>(0);
    CHECK_FALSE(world.set_ai_agent(bad));
    bad.archetype = static_cast<Archetype>(9);
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.due = kNoDate;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.last_pass = start() + 1;  // in the future
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.ap = kMaxAp + 1;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.ap_month = start() + 40;
    CHECK_FALSE(world.set_ai_agent(bad));
    CHECK(world.ai().agents.size() == 3);

    // Tiers: 1...3, tier <= base_tier, tier_until exactly for a promoted agent.
    bad = agent(1);
    bad.tier = 0;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.base_tier = 4;
    bad.tier = 4;
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.base_tier = 2;
    bad.tier = 3;  // below the base one
    CHECK_FALSE(world.set_ai_agent(bad));
    bad = agent(1);
    bad.tier = 1;  // promoted without a return date
    CHECK_FALSE(world.set_ai_agent(bad));
    bad.tier_until = start() + 90;
    REQUIRE(world.set_ai_agent(bad));
    bad.tier = bad.base_tier;  // not promoted but with a return date
    CHECK_FALSE(world.set_ai_agent(bad));
    bad.tier_until = kNoDate;
    REQUIRE(world.set_ai_agent(bad));
    pat::test::require_valid(world);
}

TEST_CASE("ai: the player's house and the autopilot") {
    World world = make_ai_world();
    pat::test::start_game(world, DynastyId(1));

    Agent row = agent(1);
    CHECK_FALSE(world.set_ai_agent(row));  // Agent for the house of the player
    row.mode = HouseAiMode::Background;
    CHECK_FALSE(world.set_ai_agent(row));
    row.mode = HouseAiMode::Player;
    REQUIRE(world.set_ai_agent(row));
    CHECK(house_ai_mode(world, DynastyId(1)) == HouseAiMode::Player);
    CHECK_FALSE(is_ai_managed(world, DynastyId(1)));  // the player acts for himself

    Agent other = agent(0);
    other.mode = HouseAiMode::Player;  // Player is the mark of the player's house only
    CHECK_FALSE(world.set_ai_agent(other));
    other.mode = HouseAiMode::Background;
    REQUIRE(world.set_ai_agent(other));
    CHECK_FALSE(is_ai_managed(world, DynastyId(0)));
    other.mode = HouseAiMode::Agent;
    REQUIRE(world.set_ai_agent(other));
    CHECK(is_ai_managed(world, DynastyId(0)));
    pat::test::require_valid(world);

    // Autopilot only with the flag; then the house of the player is managed like any other.
    row.mode = HouseAiMode::Autopilot;
    CHECK_FALSE(world.set_ai_agent(row));
    REQUIRE(world.set_ai_options(Difficulty::Realistic, kAllowPlayerAutopilot));
    REQUIRE(world.set_ai_agent(row));
    CHECK(is_ai_managed(world, DynastyId(1)));
    pat::test::require_valid(world);
}

TEST_CASE("ai: at most kMaxAgents agents") {
    World world = make_ai_world(static_cast<std::uint32_t>(kMaxAgents) + 2);
    for (std::uint32_t i = 0; i < kMaxAgents; ++i) {
        REQUIRE(world.set_ai_agent(agent(i)));
    }
    CHECK_FALSE(world.set_ai_agent(agent(static_cast<std::uint32_t>(kMaxAgents))));
    CHECK(world.ai().agents.size() == kMaxAgents);
    REQUIRE(world.set_ai_agent(agent(5)));  // a replacement is not a new row
    pat::test::require_valid(world);
    REQUIRE(world.remove_ai_agent(DynastyId(7)));
    REQUIRE(world.set_ai_agent(agent(static_cast<std::uint32_t>(kMaxAgents))));
    pat::test::require_valid(world);
}

TEST_CASE("ai: commitments aim at living objects") {
    World world = make_ai_world();
    const CharacterId target = person(world, 1);

    Agent row = agent(0);
    row.commit_goal = static_cast<std::uint8_t>(GoalKind::SecureLine);
    CHECK_FALSE(world.set_ai_agent(row));  // a goal without an object
    row.commit_object = object_key(ObjKind::Person, target.value());
    CHECK_FALSE(world.set_ai_agent(row));  // no date
    row.commit_since = start();
    row.commit_utility = 800;
    REQUIRE(world.set_ai_agent(row));

    row.commit_utility = kMaxUtility + 1;
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_utility = 800;
    row.commit_goal = 8;  // not a goal of M1
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_goal = 2;
    row.commit_object = object_key(ObjKind::Person, 999);  // nobody
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = object_key(ObjKind::Person, 0xFFFF'FFFFU);
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = object_key(ObjKind::Province, 77);  // no such province
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = object_key(ObjKind::Dynasty, 77);
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = (std::uint64_t{99} << 56) | 1;  // an unknown kind
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = object_key(ObjKind::Person, 0) | (std::uint64_t{1} << 40);  // bits between
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = object_key(ObjKind::Offer, 12345);  // another table owns the offers
    REQUIRE(world.set_ai_agent(row));

    // A commitment that is over leaves nothing behind.
    row.commit_goal = 0;
    CHECK_FALSE(world.set_ai_agent(row));
    row.commit_object = 0;
    CHECK_FALSE(world.set_ai_agent(row));  // since and utility remain
    row.commit_since = kNoDate;
    row.commit_utility = 0;
    REQUIRE(world.set_ai_agent(row));
    pat::test::require_valid(world);
}

TEST_CASE("ai: goals") {
    World world = make_ai_world();
    CHECK_FALSE(world.set_ai_goal(goal_row(0, GoalKind::GainOffice)));  // no agent
    REQUIRE(world.set_ai_agent(agent(0)));
    REQUIRE(world.set_ai_agent(agent(1)));

    REQUIRE(world.set_ai_goal(goal_row(1, GoalKind::KeepOrder)));
    REQUIRE(world.set_ai_goal(goal_row(0, GoalKind::ProtectSelf)));
    REQUIRE(world.set_ai_goal(goal_row(0, GoalKind::GainOffice)));
    const auto of_zero = world.ai_goals_of(DynastyId(0));
    REQUIRE(of_zero.size() == 2);
    CHECK(of_zero[0].goal == GoalKind::GainOffice);
    CHECK(of_zero[1].goal == GoalKind::ProtectSelf);
    CHECK(world.ai_goals_of(DynastyId(1)).size() == 1);
    CHECK(world.ai_goals_of(DynastyId(2)).empty());
    CHECK(world.find_ai_goal(DynastyId(1), GoalKind::KeepOrder) != nullptr);
    CHECK(world.find_ai_goal(DynastyId(1), GoalKind::GainOffice) == nullptr);

    Goal row = goal_row(0, GoalKind::ProtectSelf);
    row.utility = -2500;
    REQUIRE(world.set_ai_goal(row));  // a replacement
    CHECK(world.ai().goals.size() == 3);
    CHECK(world.find_ai_goal(DynastyId(0), GoalKind::ProtectSelf)->utility == -2500);

    Goal bad = goal_row(0, GoalKind::GrowWealth);
    bad.goal = static_cast<GoalKind>(0);
    CHECK_FALSE(world.set_ai_goal(bad));
    bad.goal = static_cast<GoalKind>(8);
    CHECK_FALSE(world.set_ai_goal(bad));
    bad = goal_row(0, GoalKind::GrowWealth);
    bad.utility = kMaxUtility + 1;
    CHECK_FALSE(world.set_ai_goal(bad));
    bad = goal_row(0, GoalKind::GrowWealth);
    bad.flags = 4;
    CHECK_FALSE(world.set_ai_goal(bad));
    bad = goal_row(0, GoalKind::GrowWealth);
    bad.held_since = kNoDate;  // the current goal is held since a day
    CHECK_FALSE(world.set_ai_goal(bad));
    bad.flags = 0;
    REQUIRE(world.set_ai_goal(bad));
    bad = goal_row(0, GoalKind::GainFavor);
    bad.bias_pm = 200;  // a bias has an end
    CHECK_FALSE(world.set_ai_goal(bad));
    bad.bias_until = start() + 180;
    REQUIRE(world.set_ai_goal(bad));
    bad.bias_pm = kMaxBiasPm + 1;
    CHECK_FALSE(world.set_ai_goal(bad));
    bad.bias_pm = -kMaxBiasPm;
    REQUIRE(world.set_ai_goal(bad));
    pat::test::require_valid(world);

    REQUIRE(world.remove_ai_goal(DynastyId(0), GoalKind::GainFavor));
    CHECK_FALSE(world.remove_ai_goal(DynastyId(0), GoalKind::GainFavor));
    pat::test::require_valid(world);
}

TEST_CASE("ai: frames of interrupted passes") {
    World world = make_ai_world();
    CHECK_FALSE(world.set_ai_frame(frame_row(0)));  // no agent
    REQUIRE(world.set_ai_agent(agent(0)));
    REQUIRE(world.set_ai_agent(agent(2)));

    REQUIRE(world.set_ai_frame(frame_row(2)));
    REQUIRE(world.set_ai_frame(frame_row(0)));
    CHECK(world.ai().frames[0].dynasty == DynastyId(0));
    CHECK(world.ai().frames[1].dynasty == DynastyId(2));
    Frame row = frame_row(0);
    row.step = 9;
    REQUIRE(world.set_ai_frame(row));  // one frame per agent: a replacement
    CHECK(world.ai().frames.size() == 2);
    CHECK(world.find_ai_frame(DynastyId(0))->step == 9);

    Frame bad = frame_row(0);
    bad.goals = {0, 0};
    CHECK_FALSE(world.set_ai_frame(bad));
    bad.goals = {1, 9};
    CHECK_FALSE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.goal_index = 2;
    CHECK_FALSE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.goals = {3, 0};  // one goal: the index stays at 0
    bad.goal_index = 1;
    CHECK_FALSE(world.set_ai_frame(bad));
    bad.goal_index = 0;
    REQUIRE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.planner = static_cast<PlannerId>(9);
    CHECK_FALSE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.started = start() + 1;
    CHECK_FALSE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.cursor = 5;  // not a key
    CHECK_FALSE(world.set_ai_frame(bad));
    bad.cursor = object_key(ObjKind::Person, 123456);  // a cursor is a position: it need not live
    REQUIRE(world.set_ai_frame(bad));
    bad = frame_row(0);
    bad.best_score = 100;  // a score without a candidate
    CHECK_FALSE(world.set_ai_frame(bad));
    bad.best_key = object_key(ObjKind::Province, 2);
    REQUIRE(world.set_ai_frame(bad));
    bad.best_score = kMaxUtility + 1;
    CHECK_FALSE(world.set_ai_frame(bad));
    bad.best_score = 100;
    bad.best_key = object_key(ObjKind::Province, 50);
    CHECK_FALSE(world.set_ai_frame(bad));
    pat::test::require_valid(world);

    REQUIRE(world.clear_ai_frame(DynastyId(2)));
    CHECK_FALSE(world.clear_ai_frame(DynastyId(2)));
    CHECK(world.find_ai_frame(DynastyId(2)) == nullptr);
    pat::test::require_valid(world);
}

TEST_CASE("ai: cooldowns, the room of an agent and the expiry") {
    World world = make_ai_world();
    CHECK_FALSE(world.set_ai_cooldown(cooldown_row(0, GoalKind::SecureLine, 0, 10)));  // no agent
    REQUIRE(world.set_ai_agent(agent(0)));
    REQUIRE(world.set_ai_agent(agent(1)));

    const std::uint64_t province1 = object_key(ObjKind::Province, 1);
    REQUIRE(world.set_ai_cooldown(cooldown_row(1, GoalKind::GainOffice, province1, 30)));
    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::SecureLine, object_key(ObjKind::Offer, 9), 20)));
    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, province1, 10)));
    const auto of_zero = world.ai_cooldowns_of(DynastyId(0));
    REQUIRE(of_zero.size() == 2);
    CHECK(of_zero[0].goal == GoalKind::GainOffice);  // ascending (goal, object)
    CHECK(of_zero[1].goal == GoalKind::SecureLine);
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::GainOffice, province1) != nullptr);
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::GainFavor, province1) == nullptr);

    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, province1, 15)));  // a replacement
    CHECK(world.ai().cooldowns.size() == 3);
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::GainOffice, province1)->until == start() + 15);

    CHECK_FALSE(world.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, province1, -1)));  // in the past
    CHECK_FALSE(
        world.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, object_key(ObjKind::Dynasty, 40), 5)));
    CHECK_FALSE(world.set_ai_cooldown(cooldown_row(0, static_cast<GoalKind>(0), province1, 5)));

    // The room of an agent: the one nearest to its end leaves; a newcomer ending even earlier is dropped.
    World full = make_ai_world();
    REQUIRE(full.set_ai_agent(agent(0)));
    for (std::uint32_t i = 0; i < kMaxCooldownsPerAgent; ++i) {
        REQUIRE(full.set_ai_cooldown(
            cooldown_row(0, GoalKind::GainOffice, object_key(ObjKind::Offer, i), 10 + static_cast<int>(i))));
    }
    REQUIRE(full.ai_cooldowns_of(DynastyId(0)).size() == kMaxCooldownsPerAgent);
    CHECK_FALSE(
        full.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, object_key(ObjKind::Offer, 500), 5)));
    CHECK(full.find_ai_cooldown(DynastyId(0), GoalKind::GainOffice, object_key(ObjKind::Offer, 500)) ==
          nullptr);
    REQUIRE(
        full.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, object_key(ObjKind::Offer, 501), 200)));
    CHECK(full.ai_cooldowns_of(DynastyId(0)).size() == kMaxCooldownsPerAgent);
    CHECK(full.find_ai_cooldown(DynastyId(0), GoalKind::GainOffice, object_key(ObjKind::Offer, 0)) ==
          nullptr);
    CHECK(full.find_ai_cooldown(DynastyId(0), GoalKind::GainOffice, object_key(ObjKind::Offer, 1)) !=
          nullptr);
    // A replacement of a stored row needs no room.
    REQUIRE(full.set_ai_cooldown(cooldown_row(0, GoalKind::GainOffice, object_key(ObjKind::Offer, 1), 12)));
    // The room is per agent.
    REQUIRE(full.set_ai_agent(agent(2)));
    REQUIRE(full.set_ai_cooldown(cooldown_row(2, GoalKind::GainOffice, object_key(ObjKind::Offer, 0), 11)));
    pat::test::require_valid(full);

    // Expiry: a cooldown that ended stays one day, then the invariant complains; drop_expired removes it.
    REQUIRE(world.remove_ai_cooldown(DynastyId(1), GoalKind::GainOffice, province1));
    CHECK_FALSE(world.remove_ai_cooldown(DynastyId(1), GoalKind::GainOffice, province1));
    for (int i = 0; i < 16; ++i) {
        (void)world.advance_day();
    }
    pat::test::require_valid(world);  // the one with until = start + 15 ended yesterday
    (void)world.advance_day();
    CHECK(invariant_fails(world, "I-7"));
    CHECK(world.drop_expired_ai_cooldowns() == 1);  // the +20 one lives
    CHECK(world.ai().cooldowns.size() == 1);
    pat::test::require_valid(world);
}

TEST_CASE("ai: the ring of the decision log") {
    World world = make_ai_world();
    CHECK_FALSE(world.append_ai_log(log_row(0)).has_value());  // no agent
    REQUIRE(world.set_ai_agent(agent(0)));
    REQUIRE(world.set_ai_agent(agent(1)));

    std::vector<std::uint32_t> expected_zero;
    for (std::uint32_t i = 0; i < kLogRing + 10; ++i) {
        const auto seq = world.append_ai_log(log_row(0, static_cast<int>(i)));
        REQUIRE(seq.has_value());
        CHECK(*seq == 2 * i + 1);  // the counter is shared: the other agent takes the even numbers
        expected_zero.push_back(*seq);
        REQUIRE(world.append_ai_log(log_row(1)).has_value());
    }
    const auto ring = world.ai_log_of(DynastyId(0));
    REQUIRE(ring.size() == kLogRing);  // the ten oldest left
    CHECK(ring.front().seq == expected_zero[10]);
    CHECK(ring.back().seq == expected_zero.back());
    CHECK(ring.front().utility == 10);
    CHECK(std::ranges::is_sorted(ring, {}, &LogEntry::seq));
    CHECK(world.ai_log_of(DynastyId(1)).size() == kLogRing);
    CHECK(world.ai_log_of(DynastyId(2)).empty());
    CHECK(world.ai().meta.next_log_seq == 2 * (kLogRing + 10) + 1);
    pat::test::require_valid(world);

    // Refused records change nothing, not even the counter.
    const std::uint32_t counter = world.ai().meta.next_log_seq;
    LogEntry bad = log_row(0);
    bad.outcome = static_cast<Outcome>(0);
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.outcome = static_cast<Outcome>(8);
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.goal = 8;
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.date = start() + 1;
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.utility = kMaxUtility + 1;
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.object = 77;  // not a key
    CHECK_FALSE(world.append_ai_log(bad).has_value());
    bad = log_row(0);
    bad.object = 0;  // no object, a goal that is not a goal
    bad.goal = 0;
    REQUIRE(world.append_ai_log(bad).has_value());
    CHECK(world.ai().meta.next_log_seq == counter + 1);
    // A record is history: an object that is gone since does not make it wrong.
    bad = log_row(0);
    bad.object = object_key(ObjKind::Person, 424242);
    REQUIRE(world.append_ai_log(bad).has_value());
    pat::test::require_valid(world);
}

TEST_CASE("ai: a death clears the references to the dead person") {
    World world = make_ai_world();
    const CharacterId target = person(world, 1);
    const CharacterId other = person(world, 1);
    const std::uint64_t dead_key = object_key(ObjKind::Person, target.value());
    const std::uint64_t other_key = object_key(ObjKind::Person, other.value());

    Agent row = agent(0);
    row.commit_goal = static_cast<std::uint8_t>(GoalKind::SecureLine);
    row.commit_object = dead_key;
    row.commit_since = start();
    row.commit_utility = 700;
    REQUIRE(world.set_ai_agent(row));
    Agent row2 = agent(2);
    row2.commit_goal = static_cast<std::uint8_t>(GoalKind::GainFavor);
    row2.commit_object = other_key;
    row2.commit_since = start();
    row2.commit_utility = 500;
    REQUIRE(world.set_ai_agent(row2));
    Goal committed = goal_row(0, GoalKind::SecureLine);
    committed.flags = kGoalCurrent | kGoalCommitted;
    REQUIRE(world.set_ai_goal(committed));

    Frame frame = frame_row(0);
    frame.best_key = dead_key;
    frame.best_score = 650;
    frame.best_tag = 66;
    frame.cursor = dead_key;
    REQUIRE(world.set_ai_frame(frame));
    Frame frame2 = frame_row(2);
    frame2.best_key = other_key;
    frame2.best_score = 20;
    REQUIRE(world.set_ai_frame(frame2));

    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::SecureLine, dead_key, 100)));
    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::SecureLine, other_key, 100)));
    REQUIRE(world.set_ai_cooldown(cooldown_row(2, GoalKind::GainFavor, dead_key, 100)));
    LogEntry log = log_row(0);
    log.object = dead_key;
    REQUIRE(world.append_ai_log(log).has_value());
    pat::test::require_valid(world);

    REQUIRE(world.die(target, CauseOfDeath::Illness));
    pat::test::require_valid(world);  // at once: no waiting a day

    const Agent* a0 = world.find_ai_agent(DynastyId(0));
    REQUIRE(a0 != nullptr);
    CHECK(a0->commit_goal == 0);
    CHECK(a0->commit_object == 0);
    CHECK(a0->commit_since == kNoDate);
    CHECK(a0->commit_utility == 0);
    CHECK((world.find_ai_goal(DynastyId(0), GoalKind::SecureLine)->flags & kGoalCommitted) == 0);
    CHECK((world.find_ai_goal(DynastyId(0), GoalKind::SecureLine)->flags & kGoalCurrent) != 0);
    CHECK(world.find_ai_frame(DynastyId(0))->best_key == 0);
    CHECK(world.find_ai_frame(DynastyId(0))->best_score == 0);
    CHECK(world.find_ai_frame(DynastyId(0))->best_tag == 0);
    CHECK(world.find_ai_frame(DynastyId(0))->cursor == dead_key);  // a position, not a reference
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::SecureLine, dead_key) == nullptr);
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::SecureLine, other_key) != nullptr);
    CHECK(world.find_ai_cooldown(DynastyId(2), GoalKind::GainFavor, dead_key) == nullptr);
    CHECK(world.ai_log_of(DynastyId(0)).front().object == dead_key);  // history stays

    // What does not name the dead stays.
    CHECK(world.find_ai_agent(DynastyId(2))->commit_object == other_key);
    CHECK(world.find_ai_frame(DynastyId(2))->best_key == other_key);
    // And nothing can aim at him any more.
    CHECK_FALSE(world.set_ai_cooldown(cooldown_row(0, GoalKind::SecureLine, dead_key, 100)));
}

TEST_CASE("ai: an extinction removes the agent of the house with all its rows") {
    World world = make_ai_world();
    const CharacterId last = world.members_of(DynastyId(1)).front();  // the only member of the house

    for (const std::uint32_t house : {0U, 1U, 2U}) {
        REQUIRE(world.set_ai_agent(agent(house)));
        REQUIRE(world.set_ai_goal(goal_row(house, GoalKind::GrowWealth)));
        REQUIRE(world.set_ai_frame(frame_row(house)));
        REQUIRE(world.set_ai_cooldown(
            cooldown_row(house, GoalKind::GrowWealth, object_key(ObjKind::Offer, 3), 50)));
        REQUIRE(world.append_ai_log(log_row(house)).has_value());
    }
    // The cooldown on the extinct house as an object is no reference to a living person: it stays.
    REQUIRE(world.set_ai_cooldown(cooldown_row(0, GoalKind::GainFavor, object_key(ObjKind::Dynasty, 1), 50)));
    pat::test::require_valid(world);

    REQUIRE(world.die(last, CauseOfDeath::Illness));
    REQUIRE(world.dynasty_extinct(DynastyId(1)));
    pat::test::require_valid(world);
    CHECK(world.find_ai_agent(DynastyId(1)) == nullptr);
    CHECK(world.ai_goals_of(DynastyId(1)).empty());
    CHECK(world.find_ai_frame(DynastyId(1)) == nullptr);
    CHECK(world.ai_cooldowns_of(DynastyId(1)).empty());
    CHECK(world.ai_log_of(DynastyId(1)).empty());
    CHECK(house_ai_mode(world, DynastyId(1)) == HouseAiMode::None);
    CHECK(world.ai().agents.size() == 2);
    CHECK(world.find_ai_agent(DynastyId(0)) != nullptr);
    CHECK(world.find_ai_agent(DynastyId(2)) != nullptr);
    CHECK(world.find_ai_cooldown(DynastyId(0), GoalKind::GainFavor, object_key(ObjKind::Dynasty, 1)) !=
          nullptr);
    CHECK_FALSE(world.set_ai_agent(agent(1)));  // an extinct house plays no more
    // The counters are not reused.
    CHECK(world.ai().meta.next_log_seq == 4);
}

TEST_CASE("ai: the same operations give the same tables whatever the order") {
    const auto build = [](const std::vector<std::uint32_t>& order) {
        World world = make_ai_world(8);
        for (const std::uint32_t house : order) {
            REQUIRE(world.set_ai_agent(agent(house)));
            REQUIRE(world.set_ai_goal(goal_row(house, GoalKind::GainFavor)));
            REQUIRE(world.set_ai_goal(goal_row(house, GoalKind::GainOffice)));
            REQUIRE(world.set_ai_frame(frame_row(house)));
            REQUIRE(world.set_ai_cooldown(
                cooldown_row(house, GoalKind::GainOffice, object_key(ObjKind::Offer, 1), 30)));
            REQUIRE(world.set_ai_cooldown(
                cooldown_row(house, GoalKind::GainFavor, object_key(ObjKind::Offer, 9), 30)));
        }
        return world;
    };
    const World a = build({5, 1, 7, 0, 3});
    const World b = build({0, 1, 3, 5, 7});
    CHECK(a.ai().agents == b.ai().agents);
    CHECK(a.ai().goals == b.ai().goals);
    CHECK(a.ai().frames == b.ai().frames);
    CHECK(a.ai().cooldowns == b.ai().cooldowns);
    REQUIRE(a.ai().agents.size() == 5);
    for (std::size_t i = 1; i < a.ai().agents.size(); ++i) {
        CHECK(a.ai().agents[i - 1].dynasty < a.ai().agents[i].dynasty);
    }
    for (std::size_t i = 1; i < a.ai().goals.size(); ++i) {
        CHECK(a.ai().goals[i - 1].key() < a.ai().goals[i].key());
    }
    for (std::size_t i = 1; i < a.ai().cooldowns.size(); ++i) {
        CHECK(a.ai().cooldowns[i - 1].key() < a.ai().cooldowns[i].key());
    }
    pat::test::require_valid(a);
}

TEST_CASE("ai: structural invariants that the writers cannot break") {
    World world = make_ai_world();
    Agent row = agent(0);
    row.last_pass = start();
    row.due = start();  // the next pass is not after the last one
    REQUIRE(world.set_ai_agent(row));
    CHECK(invariant_fails(world, "I-12"));
    row.due = start() + 1;
    REQUIRE(world.set_ai_agent(row));
    pat::test::require_valid(world);

    // An open frame excuses it: the pass goes on in the same slot.
    row.due = start();
    REQUIRE(world.set_ai_agent(row));
    REQUIRE(world.set_ai_frame(frame_row(0)));
    pat::test::require_valid(world);

    // A frame or a goal of a house that lost its agent cannot stand: remove_ai_agent takes them along.
    REQUIRE(world.remove_ai_agent(DynastyId(0)));
    CHECK(world.ai().frames.empty());
    CHECK_FALSE(world.remove_ai_agent(DynastyId(0)));
    pat::test::require_valid(world);
}

TEST_CASE("ai: the invariants that need the balance") {
    World world = make_ai_world();
    const AiRules rules = AiRules::defaults();
    Agent row = agent(0);
    REQUIRE(world.set_ai_agent(row));
    REQUIRE(world.set_ai_agent(agent(1)));
    CHECK(rule_problems(world, rules).empty());

    // I-3: the cap is cap_mult x max_refill x the multiplier of the difficulty.
    const std::int64_t cap = static_cast<std::int64_t>(rules.attention.cap_mult) *
                             rules.attention.max_refill * rules.difficulty[1].ap_mult_pm / 1000;
    row.ap = static_cast<std::uint16_t>(cap);
    REQUIRE(world.set_ai_agent(row));
    CHECK(rule_problems(world, rules).empty());
    row.ap = static_cast<std::uint16_t>(cap + 1);
    REQUIRE(world.set_ai_agent(row));  // a storage bound is far higher: the balance says no
    pat::test::require_valid(world);
    CHECK(rule_problems(world, rules).size() == 1);
    row.ap = 0;
    REQUIRE(world.set_ai_agent(row));

    // I-11: the carried quota.
    const std::int64_t carry =
        static_cast<std::int64_t>(rules.budget.quota_wu) * rules.budget.carry_pm / 1000;
    REQUIRE(world.set_ai_wu_carry(static_cast<std::uint32_t>(carry)));
    CHECK(rule_problems(world, rules).empty());
    REQUIRE(world.set_ai_wu_carry(static_cast<std::uint32_t>(carry + 1)));
    CHECK(rule_problems(world, rules).size() == 1);
    REQUIRE(world.set_ai_wu_carry(0));

    // I-5 and I-8 with a short life of frames and commitments.
    AiRules strict = rules;
    strict.schedule.frame_max_age_days = 1;
    strict.commitment.max_days = 1;
    REQUIRE(world.set_ai_frame(frame_row(1)));
    row.commit_goal = static_cast<std::uint8_t>(GoalKind::GainOffice);
    row.commit_object = object_key(ObjKind::Province, 0);
    row.commit_since = start();
    row.commit_utility = 100;
    REQUIRE(world.set_ai_agent(row));
    CHECK(rule_problems(world, strict).empty());
    (void)world.advance_day();
    CHECK(rule_problems(world, strict).empty());  // a day old is fine
    (void)world.advance_day();
    const auto problems = rule_problems(world, strict);
    REQUIRE(problems.size() == 2);
    CHECK(problems[0].starts_with("I-5"));
    CHECK(problems[1].starts_with("I-8"));
    CHECK(rule_problems(world, rules).empty());
    CHECK(rule_problems(make_world(), strict).empty());  // no AI: nothing to check
}
