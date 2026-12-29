#include "pat/sim/ai/army_planner.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/army/front.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

namespace {
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;
using pat::test::army::add_rebels;
constexpr DynastyId kHouse(0);

struct ArmyScene : pat::test::army::MovementFixture {
    ai::AiRules rules = ai::AiRules::defaults();

    explicit ArmyScene(ai::Difficulty difficulty = ai::Difficulty::Realistic) {
        auto own = *world.find_army(id);
        own.comp = {12'000, 0, 0, 0};
        REQUIRE(world.update_army(own));
        CharacterInit member;
        member.dynasty = kHouse;
        member.birth_date = Date::from_ymd(1670, 1, 1);
        REQUIRE(world.create_character(member).valid());
        REQUIRE(world.enable_ai(difficulty, 0));
        ai::Agent agent;
        agent.dynasty = kHouse;
        agent.due = world.today();
        agent.base_tier = agent.tier = 1;
        agent.archetype = ai::Archetype::Warrior;
        REQUIRE(world.set_ai_agent(agent));
    }

    CommandContent content() const {
        auto result = MovementFixture::content();
        result.ai = &rules;
        return result;
    }

    std::vector<Command> run() const {
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::ArmyPlanner>()));
        runtime::AgentRegistry agents;
        REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        pat::core::Arena scratch;
        WorkBudget budget;
        budget.reset(100000);
        SerialExecutor executor;
        std::vector<Command> emitted;
        TickContext tick{world.today(), {}, 0, scratch, budget, executor, emitted};
        const std::array selected{kHouse};
        runtime::run_passes(world, selected, agents, rules, content(), tick);
        return emitted;
    }
};

template <typename Payload>
std::vector<Payload> orders(std::span<const Command> commands) {
    std::vector<Payload> result;
    for (const auto& command : commands) {
        if (const auto* order = std::get_if<Payload>(&command.payload)) {
            if (type_of(command) != CommandType::AgentDeliberated)
                CHECK(command.actor == kHouse);
            result.push_back(*order);
        }
    }
    return result;
}

void check_receipt(const ArmyScene& scene,
                   std::span<const Command> commands,
                   CommandType tag,
                   ai::GoalKind goal,
                   std::int32_t ap,
                   std::uint64_t object = 0) {
    const auto journals = orders<cmd::AgentDeliberated>(commands);
    REQUIRE(journals.size() == 1);
    const auto& journal = journals.front();
    CHECK(journal.dynasty == kHouse);
    CHECK(journal.issued == 1);
    CHECK(std::ranges::count(journal.log, ai::Outcome::Issued, &ai::LogEntry::outcome) == 1);
    const auto receipt = std::ranges::find(journal.log, ai::Outcome::Issued, &ai::LogEntry::outcome);
    REQUIRE(receipt != journal.log.end());
    CHECK(receipt->date == scene.world.today());
    CHECK(receipt->dynasty == kHouse);
    CHECK(receipt->goal == static_cast<std::uint8_t>(goal));
    CHECK(receipt->object == (object ? object : ai::object_key(ai::ObjKind::Army, scene.id)));
    CHECK(receipt->tag == static_cast<std::uint16_t>(tag));
    CHECK(receipt->ap == ap);
    CHECK(receipt->reason == 1);
}

void check_suppression(const ArmyScene& scene, std::span<const Command> commands) {
    const auto moves = orders<cmd::OrderMove>(commands);
    REQUIRE(moves.size() == 1);
    CHECK(moves.front().army == scene.id);
    CHECK(moves.front().target == ProvinceId(1));
    CHECK(moves.front().append == 0);
    CHECK(army::check_move(
              scene.world, *scene.config.army_rules, scene.config.army_routes.get(), kHouse, moves.front())
              .empty());
    check_receipt(scene,
                  commands,
                  CommandType::OrderMove,
                  ai::GoalKind::KeepOrder,
                  scene.rules.command_costs.order_move);
}

std::vector<std::uint8_t> command_bytes(std::span<const Command> commands) {
    pat::core::ByteWriter bytes;
    for (const auto& command : commands)
        write_command(bytes, command);
    return bytes.take();
}
}  // namespace

TEST_CASE("ai army: managed house issues one lawful suppression order with a KeepOrder receipt") {
    ArmyScene scene;
    (void)add_rebels(scene, ProvinceId(1), 200);
    const auto before = scene.world.compute_hash();
    const auto rng = scene.world.rng().save();
    const auto commands = scene.run();
    check_suppression(scene, commands);
    CHECK(scene.world.compute_hash() == before);
    CHECK(scene.world.rng().save() == rng);
    CHECK(command_bytes(scene.run()) == command_bytes(commands));
}

TEST_CASE("ai army: suppression orders and receipts ignore nonadjacent hidden enemy variations") {
    for (const auto difficulty :
         {ai::Difficulty::Friendly, ai::Difficulty::Realistic, ai::Difficulty::Ruthless}) {
        INFO("difficulty: ", static_cast<int>(difficulty));
        ArmyScene scene(difficulty);
        for (std::uint32_t p = 2; p < 5; ++p)
            scene.world.set_province_owner(ProvinceId(p), DynastyId(1));
        (void)add_rebels(scene, ProvinceId(1), 200);
        const auto hidden = add_rebels(scene, ProvinceId(3), 500);
        const auto content = scene.content();
        const ai::AiView visible(
            scene.world, kHouse, scene.rules, nullptr, &scene.config.army_routes->graph(), &content);
        const auto armies = visible.armies();
        CHECK(std::ranges::find(armies, hidden, &army::Army::id) == armies.end());
        const auto expected = scene.run();
        check_suppression(scene, expected);
        CHECK(command_bytes(scene.run()) == command_bytes(expected));
        for (unsigned permutation = 1; permutation <= 3; ++permutation) {
            INFO("hidden permutation: ", permutation);
            auto changed = *scene.world.find_army(hidden);
            changed.comp = {10'000U * permutation, 0, 0, 0};
            changed.quality = static_cast<std::uint8_t>(30 * permutation);
            REQUIRE(scene.world.update_army(changed));
            const auto actual = scene.run();
            check_suppression(scene, actual);
            CHECK(command_bytes(actual) == command_bytes(expected));
        }
    }
}

TEST_CASE("ai army: a visible foreign army cannot replace an unavailable house force") {
    ArmyScene scene;
    auto own = *scene.world.find_army(scene.id);
    auto foreign = own;
    foreign.owner = DynastyId(1);
    const auto foreign_id = scene.world.create_army(foreign);
    REQUIRE(foreign_id);
    (void)add_rebels(scene, ProvinceId(1), 200);
    own.tag = army::ArmyTag::Levy;
    own.levy_until = scene.world.today() + 90;
    own.flags = army::kArmyResting;
    own.ready_on = scene.world.today() + 20;
    REQUIRE(scene.world.remove_army(scene.id));
    const auto levy = scene.world.create_army(own);
    REQUIRE(levy);
    scene.id = *levy;
    const auto commands = scene.run();
    CHECK(orders<cmd::OrderMove>(commands).empty());
    CHECK(orders<cmd::OrderSiege>(commands).empty());
    CHECK(orders<cmd::AssignToFront>(commands).empty());
    CHECK(orders<cmd::DisbandArmy>(commands).empty());
    const auto journals = orders<cmd::AgentDeliberated>(commands);
    REQUIRE(journals.size() == 1);
    CHECK(journals.front().issued == 0);
}

TEST_CASE("ai army: an active front call creates a lawful service order") {
    ArmyScene scene;
    army::Front front;
    front.front = army::kNorthFront;
    front.state = army::FrontState::War;
    front.state_since = front.call_since = scene.world.today();
    REQUIRE(scene.world.set_front(front));
    const auto commands = scene.run();
    const auto assignments = orders<cmd::AssignToFront>(commands);
    REQUIRE(assignments.size() == 1);
    CHECK(assignments.front().army == scene.id);
    CHECK(assignments.front().front == army::kNorthFront);
    CHECK(army::check_front_assignment(scene.world, *scene.config.army_rules, kHouse, assignments.front())
              .empty());
    check_receipt(scene,
                  commands,
                  CommandType::AssignToFront,
                  ai::GoalKind::GainFavor,
                  scene.rules.command_costs.assign_to_front);
}

TEST_CASE("ai army: front eagerness changes service preference without discounting its costs") {
    auto rules = ai::AiRules::defaults();
    rules.difficulty[static_cast<std::size_t>(ai::Difficulty::Realistic) - 1].noise_pm = 0;
    const auto warrior = static_cast<std::size_t>(ai::Archetype::Warrior) - 1;
    auto& eagerness = rules.archetypes[warrior].front_eagerness_pm;
    const ai::DecisionRules input{rules, ai::Archetype::Warrior, ai::Difficulty::Realistic, 7};
    ai::Candidate service{ai::object_key(ai::ObjKind::Army, 1),
                          static_cast<std::uint16_t>(CommandType::AssignToFront),
                          1000,
                          false,
                          false,
                          {2, 1234},
                          {}};
    auto move = service;
    move.tag = static_cast<std::uint16_t>(CommandType::OrderMove);
    ai::Candidate alternative{ai::object_key(ai::ObjKind::Dynasty, kHouse.value()),
                              static_cast<std::uint16_t>(CommandType::GiftToEmperor),
                              1000,
                              false,
                              false,
                              {},
                              500};
    eagerness = 1000;
    const auto neutral = ai::candidate_score(input, 400, service);
    const auto unchanged_move = ai::candidate_score(input, 400, move);
    const auto competing = ai::candidate_score(input, 400, alternative);
    CHECK(neutral == 379);
    CHECK(neutral == unchanged_move);
    CHECK(neutral < competing);

    eagerness = 1500;
    economy::Breakdown explanation;
    const auto eager = ai::candidate_score(input, 400, service, &explanation);
    CHECK(eager == 579);
    CHECK(eager > competing);
    CHECK(explanation.total() == eager);
    CHECK(explanation.is_consistent());
    CHECK(ai::candidate_score(input, 400, move) == unchanged_move);
    CHECK(ai::candidate_score(input, 400, alternative) == competing);
}

TEST_CASE("ai army: an active house front order records eagerness and preserves lawful AP pricing") {
    ArmyScene scene;
    scene.rules.difficulty[static_cast<std::size_t>(ai::Difficulty::Realistic) - 1].noise_pm = 0;
    const auto warrior = static_cast<std::size_t>(ai::Archetype::Warrior) - 1;
    auto& eagerness = scene.rules.archetypes[warrior].front_eagerness_pm;
    army::Front front;
    front.front = army::kNorthFront;
    front.state = army::FrontState::War;
    front.state_since = front.call_since = scene.world.today();
    REQUIRE(scene.world.set_front(front));
    const auto issued = [&](std::int32_t factor) {
        eagerness = factor;
        const auto commands = scene.run();
        const auto assignments = orders<cmd::AssignToFront>(commands);
        REQUIRE(assignments.size() == 1);
        CHECK(assignments.front().army == scene.id);
        CHECK(army::check_front_assignment(scene.world, *scene.config.army_rules, kHouse, assignments.front())
                  .empty());
        check_receipt(scene,
                      commands,
                      CommandType::AssignToFront,
                      ai::GoalKind::GainFavor,
                      scene.rules.command_costs.assign_to_front);
        const auto receipts = orders<cmd::AgentDeliberated>(commands);
        const auto at = std::ranges::find(receipts.front().log, ai::Outcome::Issued, &ai::LogEntry::outcome);
        REQUIRE(at != receipts.front().log.end());
        return *at;
    };
    const auto neutral = issued(1000);
    const auto eager = issued(1500);
    CHECK(eager.utility > neutral.utility);
    CHECK(eager.ap == neutral.ap);
}

TEST_CASE("ai army: an idle house levy is released with a KeepOrder receipt") {
    ArmyScene scene;
    auto own = *scene.world.find_army(scene.id);
    own.tag = army::ArmyTag::Levy;
    own.levy_until = scene.world.today() + 90;
    REQUIRE(scene.world.remove_army(scene.id));
    const auto levy = scene.world.create_army(own);
    REQUIRE(levy);
    scene.id = *levy;
    const auto commands = scene.run();
    const auto releases = orders<cmd::DisbandArmy>(commands);
    REQUIRE(releases.size() == 1);
    CHECK(releases.front().army == scene.id);
    CHECK(releases.front().reason == cmd::ArmyDisbandReason::Owner);
    CHECK(army::check_disband(scene.world, *scene.config.army_rules, kHouse, releases.front()).empty());
    check_receipt(scene, commands, CommandType::DisbandArmy, ai::GoalKind::KeepOrder, 0);
}

TEST_CASE("ai army: a budget deferred march refreshes its disappeared target before resuming") {
    ArmyScene scene;
    const auto rebel = add_rebels(scene, ProvinceId(1), 200);
    const auto content = scene.content();
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::ArmyPlanner>()));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::PlanFrame frame;
    frame.dynasty = kHouse;
    frame.started = scene.world.today();
    frame.goals[0] = static_cast<std::uint8_t>(ai::GoalKind::KeepOrder);
    ai::Goal goal;
    goal.dynasty = kHouse;
    goal.goal = ai::GoalKind::KeepOrder;
    goal.utility = 1000;
    const runtime::GoalSet goals{goal};
    WorkBudget budget;
    runtime::TickReservations reservations;
    std::vector<Command> emitted;
    {
        const ai::AiView view(
            scene.world, kHouse, scene.rules, nullptr, &scene.config.army_routes->graph(), &content);
        const auto study_cost = view.army_work();
        REQUIRE(study_cost > 0);
        // The survey can select its march, but there is no work left for validation and its receipt.
        budget.reset(study_cost);
        runtime::DecisionLogWriter log(budget, scene.rules.budget);
        runtime::CommandSink sink(scene.world, kHouse, content, reservations, emitted, log);
        runtime::PassContext context{view, scene.rules, budget, sink, log};
        REQUIRE(agent.act(context, goals, frame) == runtime::StepResult::NeedMoreBudget);
        CHECK(frame.planner == ai::PlannerId::Army);
        CHECK(frame.best_key == ai::object_key(ai::ObjKind::Army, scene.id));
        CHECK(frame.best_tag == static_cast<std::uint16_t>(CommandType::OrderMove));
        CHECK(emitted.empty());
        CHECK(sink.spent() == 0);
        CHECK(log.entries().empty());
    }
    REQUIRE(scene.world.remove_army(rebel));
    (void)scene.world.advance_day();
    const ai::AiView view(
        scene.world, kHouse, scene.rules, nullptr, &scene.config.army_routes->graph(), &content);
    budget.reset(100000);
    runtime::DecisionLogWriter log(budget, scene.rules.budget);
    runtime::CommandSink sink(scene.world, kHouse, content, reservations, emitted, log);
    runtime::PassContext resumed{view, scene.rules, budget, sink, log};
    CHECK(agent.act(resumed, goals, frame) == runtime::StepResult::Nothing);
    CHECK(emitted.empty());
    CHECK(sink.issued() == 0);
    CHECK(sink.spent() == 0);
    CHECK(frame.best_key == 0);
    CHECK_FALSE(runtime::ArmyPlanner().materialize(
        view, ai::GoalKind::KeepOrder, ai::object_key(ai::ObjKind::Army, scene.id), CommandType::OrderMove));
}

TEST_CASE("ai army: an unsupported house revolt raises a lawful levy with a dynasty receipt") {
    ArmyScene scene;
    (void)add_rebels(scene, ProvinceId(1), 200);
    REQUIRE(scene.world.remove_army(scene.id));
    REQUIRE(scene.world.set_group_size(ProvinceId(0), economy::Group::Nobility, 1000));
    const auto commands = scene.run();
    const auto musters = orders<cmd::RaiseArmy>(commands);
    REQUIRE(musters.size() == 1);
    const auto& muster = musters.front();
    CHECK(muster.owner_kind == army::OwnerKind::Dynasty);
    CHECK(muster.dynasty == kHouse);
    CHECK(muster.tag == army::ArmyTag::Levy);
    CHECK(army::check_raise(scene.world, *scene.config.army_rules, nullptr, kHouse, muster).empty());
    CHECK(orders<cmd::OrderMove>(commands).empty());
    check_receipt(scene,
                  commands,
                  CommandType::RaiseArmy,
                  ai::GoalKind::KeepOrder,
                  scene.rules.command_costs.raise_army,
                  ai::object_key(ai::ObjKind::Dynasty, kHouse.value()));
}
