#include "pat/sim/events/ai.hpp"
#include "pat/sim/events/world_host.hpp"
#include "pat/sim/marriage_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <string>
#include <vector>

#include "ai_fixture.hpp"
#include "event_compile_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::events;
using pat::test::dynasty_ai::Fixture;

Scope house(std::uint32_t id = 0) {
    return Scope::make(ScopeKind::Dynasty, id);
}
Scope realm() {
    return Scope::make(ScopeKind::Realm, 0);
}

void enable(Fixture& f) {
    f.enable();
    auto row = *f.world.find_ai_agent(DynastyId(0));
    row.base_tier = row.tier = 3;
    row.ap = 7;
    row.ap_month = f.world.today();
    row.commit_goal = static_cast<std::uint8_t>(ai::GoalKind::GainOffice);
    row.commit_object = ai::object_key(ai::ObjKind::Dynasty, 1);
    row.commit_since = f.world.today();
    row.commit_utility = 321;
    REQUIRE(f.world.set_ai_agent(row));
    REQUIRE(f.world.set_ai_goal(
        {DynastyId(0), ai::GoalKind::GainOffice, 321, ai::kGoalCurrent, f.world.today()}));
}

EffectEnv environment(const Fixture& f, const MarriageRules* marriage = nullptr) {
    EffectEnv env;
    env.triggers.world = &f.world;
    env.triggers.marriage = marriage;
    return env;
}

std::string event(std::string_view fields, std::string_view scope = "dynasty") {
    return std::format(R"(event "t.ai" {{
        scope = {} type = hidden category = general on = {}
        {}
    }})",
                       scope,
                       scope == "dynasty" ? "on_succession" : "on_game_start",
                       fields);
}
}  // namespace

TEST_CASE("event AI: live catalog entries preserve the reserved ranges and enum order") {
    const auto catalog = Catalog::standard();
    std::array<bool, 9> reads{};
    std::array<bool, 3> writes{};
    for (const auto& entry : catalog.entries()) {
        if (entry.code >= 1350 && entry.code <= 1358) {
            REQUIRE((entry.space == NameSpace::Predicate || entry.space == NameSpace::Value));
            CHECK_FALSE(reads[entry.code - 1350]);
            reads[entry.code - 1350] = true;
        } else if (entry.code >= 2440 && entry.code <= 2442) {
            REQUIRE(entry.space == NameSpace::Effect);
            CHECK_FALSE(writes[entry.code - 2440]);
            writes[entry.code - 2440] = true;
        } else {
            CHECK_FALSE((entry.code >= 1359 && entry.code <= 1369));
            CHECK_FALSE((entry.code >= 2443 && entry.code <= 2459));
            continue;
        }
        CAPTURE(entry.name);
        CHECK(entry.stub.empty());
        REQUIRE_FALSE(entry.example.empty());
        const auto text = event(std::format("{} {{ {} }}",
                                            entry.space == NameSpace::Effect ? "immediate" : "trigger",
                                            entry.example),
                                scope_allowed(entry.from, ScopeKind::Dynasty) ? "dynasty" : "realm");
        const auto compiled =
            pat::event_fixture::compile_event_files({{"events/ai_example.pd", text}}, {}, catalog);
        INFO(compiled.all_errors());
        CHECK(compiled.ok());
    }
    CHECK(std::ranges::count(reads, true) == 9);
    CHECK(std::ranges::count(writes, true) == 3);
    const auto* utility = catalog.find_code(NameSpace::Value, kValAiGoalUtility);
    REQUIRE(utility != nullptr);
    CHECK(utility->suffixes == std::vector<std::string>(ai::kGoalKeys.begin(), ai::kGoalKeys.end()));
    const auto* archetype = catalog.find_code(NameSpace::Predicate, kTrigHasAiArchetype);
    REQUIRE(archetype != nullptr);
    REQUIRE(archetype->args.size() == 1);
    CHECK(archetype->args.front().enum_values ==
          std::vector<std::string>(ai::kArchetypeKeys.begin(), ai::kArchetypeKeys.end()));
}

TEST_CASE("event AI: pure readings use stable enum indices and distinguish current goals from bias rows") {
    Fixture f;
    enable(f);
    MarriageRules marriage;
    marriage.matchmaker.ai_may_propose_to_player = true;
    const auto env = environment(f, &marriage);
    const auto before = f.world.ai();
    const auto catalog = Catalog::standard();
    WorldVmHost host(f.world, catalog, env.triggers);
    CHECK(host.load(house(), kValAiTier, {}) == word_from_int(3));
    CHECK(host.load(house(), kValAiAttention, {}) == word_from_int(7));
    CHECK(host.load(realm(), kValAiDifficulty, {}) == word_from_int(2));
    CHECK(host.predicate(realm(), kTrigAiMayProposeToPlayer, {}));
    marriage.matchmaker.ai_may_propose_to_player = false;
    CHECK_FALSE(host.predicate(realm(), kTrigAiMayProposeToPlayer, {}));
    CHECK(host.predicate(house(), kTrigIsAiAgent, {}));
    for (std::int32_t goal = 0; goal < ai::kLastGoalKind; ++goal) {
        const std::array args{word_from_int(goal)};
        CHECK(host.predicate(house(), kTrigHasAiGoal, args) == (goal == 0));
        CHECK(host.predicate(house(), kTrigAiCommittedTo, args) == (goal == 0));
        CHECK(host.load(house(), kValAiGoalUtility, args) == word_from_int(goal == 0 ? 321 : 0));
    }
    CHECK(f.world.ai() == before);
    REQUIRE(f.world.set_ai_goal(
        {DynastyId(0), ai::GoalKind::SecureLine, -456, 0, kNoDate, 100, f.world.today() + 10}));
    CHECK_FALSE(host.predicate(house(), kTrigHasAiGoal, std::array{word_from_int(1)}));
    CHECK(host.load(house(), kValAiGoalUtility, std::array{word_from_int(1)}) == word_from_int(-456));
    for (std::int32_t key = 0; key < ai::kLastArchetype; ++key) {
        auto agent = *f.world.find_ai_agent(DynastyId(0));
        agent.archetype = static_cast<ai::Archetype>(key + 1);
        REQUIRE(f.world.set_ai_agent(agent));
        CHECK(host.predicate(house(), kTrigHasAiArchetype, std::array{word_from_int(key)}));
        CHECK_FALSE(host.predicate(
            house(), kTrigHasAiArchetype, std::array{word_from_int((key + 1) % ai::kLastArchetype)}));
    }
    for (const auto difficulty :
         {ai::Difficulty::Friendly, ai::Difficulty::Realistic, ai::Difficulty::Ruthless}) {
        REQUIRE(f.world.set_ai_options(difficulty, 0));
        CHECK(host.load(realm(), kValAiDifficulty, {}) ==
              word_from_int(static_cast<std::int32_t>(difficulty)));
    }
}

TEST_CASE("event AI: compiled scripts read all AI values and translate effects without changing the world") {
    const auto catalog = Catalog::standard();
    const auto compiled = pat::event_fixture::compile_event_files({{"events/ai.pd", event(R"(
        trigger {
            has_ai_archetype = ambitious has_ai_goal = gain_office
            ai_goal_utility.gain_office = 321 ai_tier = 3
            is_ai_agent = yes ai_attention = 7 ai_committed_to = gain_office
        }
        immediate {
            set_ai_tier = { tier = 1 days = 90 }
            add_ai_goal_bias = { goal = gain_office value = 200 days = 180 }
            set_ai_archetype = reformer
        }
    )")}},
                                                                  {},
                                                                  catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto* definition = compiled.set->find("t.ai");
    REQUIRE(definition != nullptr);
    REQUIRE(definition->trigger.has_value());
    REQUIRE(definition->immediate.has_value());
    Fixture f;
    enable(f);
    const auto env = environment(f);
    const auto before = f.world.ai();
    WorldVmHost host(f.world, catalog, env.triggers);
    Vm vm;
    RunOptions options;
    options.root = house();
    options.kind = Kind::Trigger;
    REQUIRE(vm.run(*definition->trigger, host, options).truthy());
    options.kind = Kind::Effect;
    const auto result = vm.run(*definition->immediate, host, options);
    REQUIRE(result.ok);
    std::vector<Command> orders;
    std::vector<EffectIssue> issues;
    REQUIRE(effects_to_commands(env, result.commands, orders, &issues) == 3);
    CHECK(issues.empty());
    REQUIRE(orders.size() == 3);
    CHECK(std::get<cmd::SetAgentTier>(orders[0].payload) ==
          cmd::SetAgentTier{DynastyId(0), 1, f.world.today() + 90, 15});
    CHECK(std::get<cmd::AdjustAgentGoal>(orders[1].payload) ==
          cmd::AdjustAgentGoal{DynastyId(0), 1, 200, f.world.today() + 180});
    CHECK(std::get<cmd::ConfigureAgent>(orders[2].payload) ==
          cmd::ConfigureAgent{
              DynastyId(0), ai::AgentKind::Dynasty, HouseAiMode::Agent, 3, ai::Archetype::Reformer, 0});
    for (const auto& order : orders)
        CHECK_FALSE(order.actor.valid());
    PreviewRecorder preview;
    options.mode = Mode::Preview;
    options.preview = &preview;
    REQUIRE(vm.run(*definition->immediate, host, options).ok);
    std::vector<Command> preview_orders;
    for (const auto& line : preview.events()) {
        REQUIRE(line.type == PreviewEvent::Type::Line);
        CHECK(effect_commands(env, line.code, line.scope, line.args, preview_orders) == EffectStatus::Issued);
    }
    CHECK(preview_orders == orders);
    CHECK(f.world.ai() == before);
    for (const auto& order : orders)
        f.execute(order);
    const auto* agent = f.world.find_ai_agent(DynastyId(0));
    REQUIRE(agent != nullptr);
    CHECK(agent->tier == 1);
    CHECK(agent->base_tier == 3);
    CHECK(agent->archetype == ai::Archetype::Reformer);
    CHECK(agent->ap == 7);
    CHECK(agent->commit_goal == 1);
    const auto* goal = f.world.find_ai_goal(DynastyId(0), ai::GoalKind::GainOffice);
    REQUIRE(goal != nullptr);
    CHECK(goal->utility == 321);
    CHECK(goal->bias_pm == 200);
    CHECK(goal->bias_until == f.world.today() + 180);
}

TEST_CASE("event AI: unknown enum keys, suffixes, scopes and extra modes fail compilation") {
    const auto catalog = Catalog::standard();
    for (const auto text : {"trigger { has_ai_archetype = unknown }",
                            "trigger { has_ai_goal = unknown }",
                            "trigger { ai_committed_to = unknown }",
                            "trigger { ai_goal_utility.unknown > 0 }",
                            "immediate { set_ai_archetype = unknown }",
                            "immediate { add_ai_goal_bias = { goal = unknown value = 200 days = 180 } }",
                            "immediate { set_ai_archetype = { archetype = ambitious mode = autopilot } }",
                            "trigger { ai_difficulty > 0 }"}) {
        CAPTURE(text);
        const auto compiled =
            pat::event_fixture::compile_event_files({{"events/ai_bad.pd", event(text)}}, {}, catalog);
        CHECK_FALSE(compiled.ok());
    }
}

TEST_CASE("event AI: malformed numbers and arguments produce no command") {
    Fixture f;
    enable(f);
    const auto env = environment(f);
    std::vector<Command> orders;
    const Word half = word_from_fixed(pat::core::Fixed64::from_ratio(1, 2));
    for (const auto bad :
         {word_from_int(-1), word_from_int(0), word_from_int(4), half, std::numeric_limits<Word>::max()}) {
        CHECK(ai_effect_commands(env, kEffSetAiTier, house(), std::array{bad, word_from_int(90)}, orders) ==
              EffectStatus::BadArgument);
    }
    for (const auto bad : {word_from_int(-1),
                           word_from_int(0),
                           word_from_int(1),
                           half,
                           word_from_int(kSaneDateLimit),
                           std::numeric_limits<Word>::max()}) {
        CHECK(ai_effect_commands(env, kEffSetAiTier, house(), std::array{word_from_int(1), bad}, orders) ==
              EffectStatus::BadArgument);
        CHECK(ai_effect_commands(env,
                                 kEffAddAiGoalBias,
                                 house(),
                                 std::array{word_from_int(0), word_from_int(200), bad},
                                 orders) == EffectStatus::BadArgument);
    }
    for (const auto bad : {word_from_int(-501),
                           word_from_int(501),
                           half,
                           std::numeric_limits<Word>::min(),
                           std::numeric_limits<Word>::max()}) {
        CHECK(ai_effect_commands(env,
                                 kEffAddAiGoalBias,
                                 house(),
                                 std::array{word_from_int(0), bad, word_from_int(180)},
                                 orders) == EffectStatus::BadArgument);
    }
    for (const auto code : {kTrigHasAiGoal, kValAiGoalUtility, kTrigAiCommittedTo, kTrigHasAiArchetype}) {
        for (const auto bad : {word_from_int(-1), word_from_int(8), half}) {
            const auto result = eval_ai(env.triggers, house(), code, std::array{bad});
            REQUIRE(result.has_value());
            CHECK(result->value == 0);
            CHECK_FALSE(result->has_data);
        }
    }
    CHECK(ai_effect_commands(env, kEffSetAiTier, house(), {}, orders) == EffectStatus::BadArgument);
    CHECK(ai_effect_commands(env, kEffAddAiGoalBias, house(), std::array{Word{0}}, orders) ==
          EffectStatus::BadArgument);
    CHECK(ai_effect_commands(env, kEffSetAiArchetype, house(), std::array{word_from_int(8)}, orders) ==
          EffectStatus::BadArgument);
    CHECK(ai_effect_commands(env, kEffSetAiArchetype, house(), std::array{Word{0}, Word{0}}, orders) ==
          EffectStatus::BadArgument);
    CHECK(orders.empty());
    for (const auto value : {-500, 0, 500}) {
        REQUIRE(ai_effect_commands(env,
                                   kEffAddAiGoalBias,
                                   house(),
                                   std::array{word_from_int(6), word_from_int(value), word_from_int(2)},
                                   orders) == EffectStatus::Issued);
        CHECK(std::get<cmd::AdjustAgentGoal>(orders.back().payload).bias_pm == value);
        CHECK(std::get<cmd::AdjustAgentGoal>(orders.back().payload).goal == 7);
    }
}

TEST_CASE("event AI: disabled AI, absent agents and wrong scopes remain inert") {
    Fixture f;
    auto env = environment(f);
    const auto before = f.world.ai();
    std::vector<Command> orders;
    for (std::uint16_t code = 1350; code <= 1358; ++code) {
        const auto result =
            eval_ai(env.triggers,
                    code == kValAiDifficulty || code == kTrigAiMayProposeToPlayer ? realm() : house(),
                    code,
                    {});
        REQUIRE(result.has_value());
        CHECK(result->value == 0);
        CHECK_FALSE(result->has_data);
    }
    for (const auto code : {kEffSetAiTier, kEffAddAiGoalBias, kEffSetAiArchetype})
        CHECK(ai_effect_commands(env, code, house(), {}, orders) == EffectStatus::BadScope);
    CHECK(f.world.ai() == before);
    enable(f);
    for (const auto scope : {realm(), Scope::make(ScopeKind::Character, 0), house(2), house(99)}) {
        CHECK(ai_effect_commands(env, kEffSetAiArchetype, scope, std::array{Word{0}}, orders) ==
              EffectStatus::BadScope);
        CHECK(eval_ai(env.triggers, scope, kTrigHasAiArchetype, std::array{Word{0}})->value == 0);
    }
    CHECK_FALSE(eval_ai(env.triggers, house(), 1359, {}).has_value());
    CHECK_FALSE(ai_effect_commands(env, 2443, house(), {}, orders).has_value());
    CHECK_FALSE(eval_ai({}, house(), kValAiTier, {})->has_data);
    CHECK_FALSE(eval_ai(env.triggers, realm(), kTrigAiMayProposeToPlayer, {})->has_data);
    CHECK(orders.empty());
}

TEST_CASE("event AI: background and player modes cannot be changed by effects, including player autopilot") {
    Fixture f;
    enable(f);
    auto background = *f.world.find_ai_agent(DynastyId(1));
    background.mode = HouseAiMode::Background;
    REQUIRE(f.world.set_ai_agent(background));
    pat::test::start_game(f.world, DynastyId(2));
    REQUIRE(f.world.set_ai_options(ai::Difficulty::Realistic, ai::kAllowPlayerAutopilot));
    ai::Agent player;
    player.dynasty = DynastyId(2);
    player.mode = HouseAiMode::Player;
    player.due = f.world.today();
    REQUIRE(f.world.set_ai_agent(player));
    auto env = environment(f);
    env.player_choice = true;
    std::vector<Command> orders;
    for (const auto mode : {HouseAiMode::Player, HouseAiMode::Autopilot}) {
        player.mode = mode;
        REQUIRE(f.world.set_ai_agent(player));
        CHECK(eval_ai(env.triggers, house(2), kTrigIsAiAgent, {})->value ==
              (mode == HouseAiMode::Autopilot ? 1 : 0));
        const auto before = f.world.ai();
        for (const auto target : {house(1), house(2)}) {
            CHECK(ai_effect_commands(
                      env, kEffSetAiTier, target, std::array{word_from_int(1), word_from_int(90)}, orders) ==
                  EffectStatus::BadArgument);
            CHECK(ai_effect_commands(env,
                                     kEffAddAiGoalBias,
                                     target,
                                     std::array{Word{0}, word_from_int(200), word_from_int(180)},
                                     orders) == EffectStatus::BadArgument);
            CHECK(ai_effect_commands(env, kEffSetAiArchetype, target, std::array{Word{0}}, orders) ==
                  EffectStatus::BadArgument);
        }
        CHECK_FALSE(eval_ai(env.triggers, house(1), kTrigIsAiAgent, {})->value);
        CHECK(f.world.ai() == before);
    }
    CHECK(orders.empty());
}
