#include "pat/sim/ai/event_chooser.hpp"
#include "pat/sim/ai/utility.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <utility>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
namespace ev = pat::sim::events;
using pat::core::Pcg32;

struct EventFixture : pat::test::dynasty_ai::Fixture {
    ev::Catalog catalog = ev::Catalog::standard();
    ev::EventSet events;

    EventFixture() {
        ev::EventDef event;
        event.id = "ai_event_choice";
        event.key = pat::core::fnv1a64(event.id);
        event.scope = ev::ScopeKind::Dynasty;
        event.options.resize(4);
        event.options[0].effect = effect("change_honor");
        event.options[1].effect = effect("pay");
        event.options[2].effect = effect("change_honor", 2);
        events.events.push_back(event);
    }

    ev::Program effect(std::string_view name, int repetitions = 1) const {
        const auto* entry = catalog.find(ev::NameSpace::Effect, name);
        REQUIRE(entry != nullptr);
        ev::Program program;
        for (int i = 0; i < repetitions; ++i) {
            program.code.push_back(ev::make_instr(ev::Op::kPushInt, 0, 1));
            program.code.push_back(ev::make_instr(ev::Op::kEmit, entry->code, 1));
        }
        program.code.push_back(ev::make_instr(ev::Op::kRet));
        REQUIRE(ev::validate(program).has_value());
        return program;
    }

    void goal(ai::GoalKind kind, std::int32_t utility, std::uint8_t flags = ai::kGoalCurrent) {
        ai::Goal row;
        row.dynasty = DynastyId(0);
        row.goal = kind;
        row.utility = utility;
        row.flags = flags;
        row.held_since = world.today();
        REQUIRE(world.set_ai_goal(row));
    }
};

std::int32_t term(const ai::LogEntry& log, std::uint16_t code) {
    for (const auto& entry : log.top) {
        if (entry.code == code) {
            return entry.value;
        }
    }
    FAIL_CHECK("missing event choice explanation term " << code);
    return 0;
}

TEST_CASE("ai event choice: 1000 fixed-seed draws reflect two archetypes' actual goal utilities") {
    EventFixture f;
    f.enable();
    f.rules.event_goal_signatures = {{"change_honor", ai::GoalKind::GainOffice, 300},
                                     {"pay", ai::GoalKind::GrowWealth, 300}};
    // Older custom profiles have no combined bonus ceiling.
    f.rules.event_bonus_cap_pm = 0;
    // Both goals see the same maximum need/opportunity. Personality enters goal_utility once.
    f.rules.goals.office_base = 1000;
    ai::GoalFacts facts;
    facts.best_office = 100;
    facts.monthly_cost = 100;
    facts.payback_months = 12;
    ev::OptionChoice choice;
    choice.count = 4;
    choice.avail_mask = 0b0011;
    choice.weight = {2560, 2560, 0, 0};
    const auto original = choice;
    const ai::AiEventChooser chooser(f.events, f.catalog, f.rules);
    std::array<int, 2> office_count{};
    const std::array archetypes{ai::Archetype::Ambitious, ai::Archetype::Steward};
    for (std::size_t index = 0; index < archetypes.size(); ++index) {
        CAPTURE(index);
        auto agent = *f.world.find_ai_agent(DynastyId(0));
        agent.archetype = archetypes[index];
        REQUIRE(f.world.set_ai_agent(agent));
        const ai::DecisionRules input{f.rules, archetypes[index], ai::Difficulty::Realistic, 878};
        auto expected = choice;
        for (std::size_t option = 0; option < 2; ++option) {
            const auto kind = option == 0 ? ai::GoalKind::GainOffice : ai::GoalKind::GrowWealth;
            const auto utility =
                ai::goal_utility(input, kind, ai::factors(kind, f.rules.goals, facts), {}, 0, false);
            f.goal(kind, utility.net);
            expected.weight[option] = static_cast<std::uint32_t>(
                static_cast<std::int64_t>(choice.weight[option]) * (1000 + utility.net * 300 / 1000) / 1000);
        }
        Pcg32 rng(684, 1);
        Pcg32 reference(684, 1);
        for (int draw = 0; draw < 1000; ++draw) {
            const auto result = chooser(
                f.world, f.events.events.front(), {ev::ScopeKind::Dynasty, 0}, DynastyId(0), choice, rng);
            REQUIRE(result.option < 2);
            CHECK(result.option == ev::choose_by_ai_chance(expected, reference));
            office_count[index] += result.option == 0 ? 1 : 0;
        }
        CHECK(rng.state() == reference.state());
        const auto expected_count =
            static_cast<int>(1000ULL * expected.weight[0] / (expected.weight[0] + expected.weight[1]));
        CHECK(office_count[index] >= expected_count - 50);
        CHECK(office_count[index] <= expected_count + 50);
    }
    CHECK(office_count[0] > office_count[1]);
    CHECK(choice == original);
}

TEST_CASE("ai event choice: the five M1 signals share one 20 percent cap per answer") {
    EventFixture f;
    f.enable();
    auto& event = f.events.events.front();
    const auto rules = ai::AiRules::defaults();
    f.goal(ai::GoalKind::SecureLine, 500);
    f.goal(ai::GoalKind::PreparePlot, 1500);
    for (const auto& signature : rules.event_goal_signatures) {
        CAPTURE(signature.effect);
        const auto family = signature.effect == "set_education" || signature.effect == "set_heir";
        CHECK(signature.goal == (family ? ai::GoalKind::SecureLine : ai::GoalKind::PreparePlot));
        CHECK(signature.weight_pm == 200);
        event.options[0].effect = f.effect(signature.effect);
        const ai::AiEventChooser chooser(f.events, f.catalog, rules);
        ev::OptionChoice choice;
        choice.count = 4;
        choice.avail_mask = 1;
        choice.weight = {2560, 0, 0, 0};
        Pcg32 rng(687, 1);
        const auto result = chooser(f.world, event, {ev::ScopeKind::Dynasty, 0}, DynastyId(0), choice, rng);
        REQUIRE(result.log.has_value());
        CHECK(term(*result.log, 19502) == (family ? 1100 : 1200));
    }
    auto combined = f.effect("set_heir");
    const auto second = f.effect("set_education");
    combined.code.pop_back();
    combined.code.insert(combined.code.end(), second.code.begin(), second.code.end());
    REQUIRE(ev::validate(combined).has_value());
    event.options[0].effect = std::move(combined);
    f.goal(ai::GoalKind::SecureLine, 800);
    const ai::AiEventChooser chooser(f.events, f.catalog, rules);
    ev::OptionChoice choice;
    choice.count = 4;
    choice.avail_mask = 1;
    choice.weight = {2560, 100000, 0, 0};
    Pcg32 rng(687, 2);
    const auto result = chooser(f.world, event, {ev::ScopeKind::Dynasty, 0}, DynastyId(0), choice, rng);
    REQUIRE(result.log.has_value());
    CHECK(result.option == 0);
    CHECK(term(*result.log, 19502) == 1200);
    CHECK(term(*result.log, 19500) == 3072);
}

TEST_CASE("ai event choice: background houses and inactive goals preserve ordinary weight draws") {
    EventFixture f;
    f.enable();
    f.rules.event_goal_signatures = {{"change_honor", ai::GoalKind::GainOffice, 300}};
    f.goal(ai::GoalKind::GainOffice, 1500, 0);
    const ai::AiEventChooser chooser(f.events, f.catalog, f.rules);
    ev::OptionChoice choice;
    choice.count = 4;
    choice.avail_mask = 0b1101;
    choice.weight = {2560, 999999, 5120, 1280};
    const auto original = choice;
    for (const auto house : {DynastyId(2), DynastyId(0)}) {
        Pcg32 rng(42, 54);
        Pcg32 reference(42, 54);
        for (int draw = 0; draw < 16; ++draw) {
            const auto result = chooser(f.world,
                                        f.events.events.front(),
                                        {ev::ScopeKind::Dynasty, house.value()},
                                        house,
                                        choice,
                                        rng);
            CHECK(result.option == ev::choose_by_ai_chance(choice, reference));
            if (house == DynastyId(2)) {
                CHECK_FALSE(result.log.has_value());
            }
        }
        CHECK(rng.state() == reference.state());
    }
    CHECK(choice == original);
}

TEST_CASE("ai event choice: receipts sum active signatures once per effect and retain the mask") {
    EventFixture f;
    f.enable();
    f.rules.event_goal_signatures = {{"change_honor", ai::GoalKind::GainOffice, 300},
                                     {"change_honor", ai::GoalKind::GrowWealth, -200},
                                     {"change_honor", ai::GoalKind::GainFavor, 300},
                                     {"pay", ai::GoalKind::GainOffice, 300}};
    f.goal(ai::GoalKind::GainOffice, 1000);
    f.goal(ai::GoalKind::GrowWealth, 500);
    f.goal(ai::GoalKind::GainFavor, 1500, 0);
    const ai::AiEventChooser chooser(f.events, f.catalog, f.rules);
    for (const auto option : std::array<std::uint8_t, 2>{0, 2}) {
        ev::OptionChoice choice;
        choice.count = 4;
        choice.avail_mask = static_cast<std::uint8_t>(1U << option);
        choice.weight = {2560, 999999, 2560, 999999};
        const auto original = choice;
        Pcg32 rng(7, 1);
        Pcg32 reference(7, 1);
        const auto result =
            chooser(f.world, f.events.events.front(), {ev::ScopeKind::Dynasty, 0}, DynastyId(0), choice, rng);
        CHECK(result.option == option);
        REQUIRE(result.log.has_value());
        CHECK(result.log->tag == static_cast<std::uint16_t>(CommandType::ChooseEventOption));
        CHECK(result.log->reason == 350 + option);
        CHECK(result.log->object == f.events.events.front().key);
        CHECK(result.log->dynasty == DynastyId(0));
        CHECK(term(*result.log, 19501) == 2560);
        CHECK(term(*result.log, 19502) == 1200);
        CHECK(term(*result.log, 19500) == 3072);
        (void)reference.bounded(3072);
        CHECK(rng.state() == reference.state());
        CHECK(choice == original);
    }
}

TEST_CASE("ai event choice: only answer receipts accept full event keys instead of typed objects") {
    EventFixture f;
    f.enable();
    ai::LogEntry answer;
    answer.dynasty = DynastyId(0);
    answer.date = f.world.today();
    answer.outcome = ai::Outcome::Issued;
    answer.tag = static_cast<std::uint16_t>(CommandType::ChooseEventOption);
    answer.reason = 350;
    REQUIRE(f.world.append_ai_log(answer));  // legacy row
    answer.reason = 353;
    answer.object = 0xFA03'FFFF'4B91'2310ULL;
    REQUIRE_FALSE(ai::object_key_well_formed(answer.object));
    REQUIRE(f.world.append_ai_log(answer));
    REQUIRE(f.world.ai_log_of(answer.dynasty).size() == 2);
    CHECK(f.world.ai_log_of(answer.dynasty).back().object == answer.object);
    const auto original = f.world.compute_hash();
    auto invalid = answer;
    invalid.outcome = ai::Outcome::Rejected;
    CHECK_FALSE(f.world.append_ai_log(invalid));
    invalid = answer;
    invalid.tag = static_cast<std::uint16_t>(CommandType::SetAiOptions);
    CHECK_FALSE(f.world.append_ai_log(invalid));
    for (const auto reason : std::array<std::uint16_t, 2>{349, 354}) {
        invalid = answer;
        invalid.reason = reason;
        CHECK_FALSE(f.world.append_ai_log(invalid));
    }
    CHECK(f.world.compute_hash() == original);
}

TEST_CASE("ai event choice: clamped and zero weights draw once while an empty mask draws nothing") {
    EventFixture f;
    f.enable();
    f.rules.event_goal_signatures = {{"change_honor", ai::GoalKind::GainOffice, -300}};
    f.goal(ai::GoalKind::GainOffice, 4000);
    const ai::AiEventChooser chooser(f.events, f.catalog, f.rules);
    ev::OptionChoice choice;
    choice.count = 4;
    choice.avail_mask = 0b0101;
    choice.weight = {2560, 999999, 2560, 999999};
    Pcg32 rng(6, 1);
    Pcg32 reference(6, 1);
    const auto choose = [&] {
        return chooser(
            f.world, f.events.events.front(), {ev::ScopeKind::Dynasty, 0}, DynastyId(0), choice, rng);
    };
    const auto clamped = choose();
    CHECK(clamped.option == 0);
    REQUIRE(clamped.log.has_value());
    CHECK(term(*clamped.log, 19502) == 0);
    CHECK(term(*clamped.log, 19500) == 0);
    (void)reference.bounded(1);
    CHECK(rng.state() == reference.state());
    choice.avail_mask = 0b1010;
    choice.weight = {};
    CHECK(choose().option == 1);
    (void)reference.bounded(1);
    CHECK(rng.state() == reference.state());
    choice.avail_mask = 0;
    CHECK(choose().option == ev::kNoOption);
    CHECK(rng.state() == reference.state());
}
}  // namespace
