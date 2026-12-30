#include "pat/content/ai_content.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/command_sink.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <string>

#include "army_route_fixture.hpp"
#include "court_fixture.hpp"

using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;

namespace {
struct ArmyBudgetFixture : pat::test::army::MovementFixture {
    ai::AiRules rules = ai::AiRules::defaults();
    runtime::TickReservations reservations;
    std::vector<Command> commands;
    runtime::DecisionLogWriter log;

    ArmyBudgetFixture() {
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        for (std::uint32_t d = 0; d < 2; ++d) {
            CharacterInit member;
            member.dynasty = DynastyId(d);
            member.birth_date = Date::from_ymd(1670, 1, 1);
            REQUIRE(world.create_character(member).valid());
            ai::Agent agent;
            agent.dynasty = DynastyId(d);
            agent.due = world.today();
            REQUIRE(world.set_ai_agent(agent));
        }
        army::Front front;
        front.front = army::kNorthFront;
        front.state = army::FrontState::War;
        front.state_since = world.today();
        REQUIRE(world.set_front(front));
    }

    CommandContent content() const {
        auto result = MovementFixture::content();
        result.ai = &rules;
        return result;
    }

    army::ArmyId another(ProvinceId province = ProvinceId(0)) {
        auto row = *world.find_army(id);
        row.province = row.home = province;
        const auto created = world.create_army(row);
        REQUIRE(created);
        return *created;
    }

    void fortress() {
        army::Fortress fort;
        fort.province = ProvinceId(0);
        fort.level = 1;
        fort.holder = army::FortHolder::Rebels;
        fort.garrison = fort.garrison_max = 100;
        REQUIRE(world.set_fortress(fort));
    }
};
}  // namespace

TEST_CASE("ai army budget: military AP uses nondefault loaded command costs and dated receipts") {
    auto text = pat::court_fixture::shipped_text("balance/ai.pd");
    for (const auto& [before, after] : std::array{std::pair{"order_move = 1", "order_move = 7"},
                                                  std::pair{"order_siege = 1", "order_siege = 8"},
                                                  std::pair{"assign_to_front = 2", "assign_to_front = 9"},
                                                  std::pair{"raise_army = 3", "raise_army = 10"}}) {
        const auto offset = text.find(before);
        REQUIRE(offset != std::string::npos);
        text.replace(offset, std::string(before).size(), after);
    }
    pat::data::MemorySource source("army AP fixture");
    source.add("balance/ai.pd", std::move(text));
    source.add("dynasties/m1.pd", pat::court_fixture::shipped_text("dynasties/m1.pd"));
    source.add("scenarios/m1/ai_agents.pd", pat::court_fixture::shipped_text("scenarios/m1/ai_agents.pd"));
    const auto loaded = pat::content::load_ai_content(source);
    REQUIRE(loaded);
    ArmyBudgetFixture f;
    f.rules = loaded.value().rules;
    CommandPayload payload = cmd::OrderMove{f.id, ProvinceId(1)};
    CommandType tag = CommandType::OrderMove;
    std::uint16_t cost = 7;
    SUBCASE("move") {}
    SUBCASE("siege") {
        f.fortress();
        payload = cmd::OrderSiege{f.id, ProvinceId(0)};
        tag = CommandType::OrderSiege;
        cost = 8;
    }
    SUBCASE("front assignment") {
        payload = cmd::AssignToFront{f.id};
        tag = CommandType::AssignToFront;
        cost = 9;
    }
    SUBCASE("raising retains its configured cost") {
        REQUIRE(f.world.set_group_size(ProvinceId(0), economy::Group::Nobility, 1000));
        payload = cmd::RaiseArmy{army::OwnerKind::Dynasty, DynastyId(0), {}, army::ArmyTag::Levy, {}, {}};
        tag = CommandType::RaiseArmy;
        cost = 10;
    }
    const auto content = f.content();
    runtime::CommandSink sink(f.world, DynastyId(0), content, f.reservations, f.commands, f.log, cost);
    const auto object = ai::object_key(ai::ObjKind::Army, f.id);
    const auto goal = static_cast<std::uint8_t>(ai::GoalKind::KeepOrder);
    const auto hash = f.world.compute_hash();
    CHECK(sink.emit(payload, goal, object) == runtime::EmitResult::Issued);
    CHECK(sink.spent() == cost);
    CHECK(sink.available() == 0);
    CHECK(sink.emit(payload, goal, object) == runtime::EmitResult::NoAp);
    REQUIRE(f.commands.size() == 1);
    CHECK(f.commands.front().actor == DynastyId(0));
    CHECK(type_of(f.commands.front()) == tag);
    REQUIRE(f.log.entries().size() == 2);
    const auto& issued = f.log.entries()[0];
    CHECK(issued.date == f.world.today());
    CHECK(issued.dynasty == DynastyId(0));
    CHECK(issued.goal == goal);
    CHECK(issued.object == object);
    CHECK(issued.tag == static_cast<std::uint16_t>(tag));
    CHECK(issued.ap == cost);
    CHECK(issued.outcome == ai::Outcome::Issued);
    CHECK(issued.reason == 1);
    CHECK(f.log.entries()[1].reason == 2);
    CHECK(f.log.entries()[1].ap == 0);
    CHECK(f.world.compute_hash() == hash);
    CHECK(ai::attention_cost(f.rules.command_costs, CommandType::RecallFromFront) == 0);
    CHECK(ai::attention_cost(f.rules.command_costs, CommandType::DisbandArmy) == 0);
}

TEST_CASE("ai army budget: a second order for the same army does not spend AP") {
    ArmyBudgetFixture f;
    const auto other = f.another();
    CommandPayload second = cmd::OrderMove{f.id, ProvinceId(2)};
    SUBCASE("move") {}
    SUBCASE("siege") {
        f.fortress();
        second = cmd::OrderSiege{f.id, ProvinceId(0)};
    }
    SUBCASE("front assignment") {
        second = cmd::AssignToFront{f.id};
    }
    SUBCASE("disband") {
        second = cmd::DisbandArmy{f.id};
    }
    SUBCASE("commander") {
        second = cmd::AssignCommander{f.id, {}};
    }
    SUBCASE("split") {
        second = cmd::SplitArmy{f.id, {1000, 0, 0, 0}, {}};
    }
    SUBCASE("merge destination") {
        second = cmd::MergeArmies{f.id, other};
    }
    SUBCASE("merge source") {
        second = cmd::MergeArmies{other, f.id};
    }
    const auto content = f.content();
    runtime::CommandSink sink(f.world, DynastyId(0), content, f.reservations, f.commands, f.log);
    CHECK(sink.emit(cmd::OrderMove{f.id, ProvinceId(1)}) == runtime::EmitResult::Issued);
    const auto spent = sink.spent();
    CHECK(sink.emit(second) == runtime::EmitResult::Reserved);
    CHECK(sink.spent() == spent);
    CHECK(sink.issued() == 1);
    REQUIRE(f.log.entries().size() == 2);
    CHECK(f.log.entries()[1].outcome == ai::Outcome::Skipped);
    CHECK(f.log.entries()[1].reason == 4);
    CHECK(f.log.entries()[1].ap == 0);
}

TEST_CASE("ai army budget: destinations are shared reservations and duplicate claims are stored once") {
    ArmyBudgetFixture f;
    const auto other = f.another();
    const auto third = f.another();
    const auto content = f.content();
    runtime::CommandSink sink(f.world, DynastyId(0), content, f.reservations, f.commands, f.log);
    const std::array<runtime::Reservation, 2> extra{{{ai::ObjKind::Army, f.id}, {ai::ObjKind::Province, 1}}};
    CHECK(sink.emit(cmd::OrderMove{f.id, ProvinceId(1)}, 0, 0, extra) == runtime::EmitResult::Issued);
    CHECK(f.reservations.resources.size() == 2);
    CHECK(sink.emit(cmd::OrderMove{other, ProvinceId(1)}) == runtime::EmitResult::Reserved);
    CHECK(sink.emit(cmd::OrderMove{other, ProvinceId(2)}) == runtime::EmitResult::Issued);
    CHECK(sink.emit(cmd::OrderMove{third, ProvinceId(3)}) == runtime::EmitResult::Issued);
    CHECK(sink.spent() == 3 * f.rules.command_costs.order_move);
    CHECK(f.commands.size() == 3);
}

TEST_CASE("ai army budget: siege destinations conflict with movement and another siege") {
    ArmyBudgetFixture f;
    f.fortress();
    const auto other = f.another();
    const auto third = f.another(ProvinceId(1));
    const auto content = f.content();
    runtime::CommandSink sink(f.world, DynastyId(0), content, f.reservations, f.commands, f.log);
    CHECK(sink.emit(cmd::OrderSiege{f.id, ProvinceId(0)}) == runtime::EmitResult::Issued);
    CHECK(sink.emit(cmd::OrderSiege{other, ProvinceId(0)}) == runtime::EmitResult::Reserved);
    CHECK(sink.emit(cmd::OrderMove{third, ProvinceId(0)}) == runtime::EmitResult::Reserved);
    CHECK(sink.spent() == f.rules.command_costs.order_siege);
    CHECK(f.commands.size() == 1);
}

TEST_CASE("ai army budget: recall reserves its army without inventing an AP charge") {
    ArmyBudgetFixture f;
    auto row = *f.world.find_army(f.id);
    row.pos_kind = army::PosKind::OnFront;
    row.front = army::kNorthFront;
    REQUIRE(f.world.update_army(row));
    const auto content = f.content();
    runtime::CommandSink sink(f.world, DynastyId(0), content, f.reservations, f.commands, f.log);
    CHECK(sink.emit(cmd::RecallFromFront{f.id}) == runtime::EmitResult::Issued);
    CHECK(sink.emit(cmd::RecallFromFront{f.id}) == runtime::EmitResult::Reserved);
    CHECK(sink.spent() == 0);
    CHECK(f.commands.size() == 1);
}

TEST_CASE("ai army budget: independent levy raises do not reserve an invalid province") {
    ArmyBudgetFixture f;
    f.world.set_province_owner(ProvinceId(4), DynastyId(1));
    REQUIRE(f.world.set_group_size(ProvinceId(0), economy::Group::Nobility, 1000));
    REQUIRE(f.world.set_group_size(ProvinceId(4), economy::Group::Nobility, 1000));
    const auto content = f.content();
    runtime::CommandSink first(f.world, DynastyId(0), content, f.reservations, f.commands, f.log);
    runtime::CommandSink second(f.world, DynastyId(1), content, f.reservations, f.commands, f.log);
    CHECK(
        first.emit(cmd::RaiseArmy{army::OwnerKind::Dynasty, DynastyId(0), {}, army::ArmyTag::Levy, {}, {}}) ==
        runtime::EmitResult::Issued);
    CHECK(second.emit(
              cmd::RaiseArmy{army::OwnerKind::Dynasty, DynastyId(1), {}, army::ArmyTag::Levy, {}, {}}) ==
          runtime::EmitResult::Issued);
    CHECK(f.reservations.resources.empty());
    REQUIRE(f.commands.size() == 2);
    CHECK(f.commands[0].actor == DynastyId(0));
    CHECK(f.commands[1].actor == DynastyId(1));
}
