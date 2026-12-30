#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/front_math.hpp"
#include "pat/sim/army/losses.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

Army regiment(std::uint32_t size) {
    Army army;
    army.id = 1;
    army.comp[0] = size;
    army.quality = 55;
    army.experience = 10;
    army.morale_x100 = 8500;
    army.supply_x100 = 10000;
    army.front = 1;
    return army;
}

Front northern_front() {
    Front front;
    front.front = 1;
    front.state = FrontState::War;
    front.state_since = Date::from_ymd(1701, 1, 1);
    front.call_since = front.state_since;
    front.pressure_x100 = 5000;
    front.enemy_x100 = 6000;
    return front;
}

const economy::BreakdownNode& term(const economy::Breakdown& tree, std::uint16_t code) {
    const auto index = tree.find(code);
    REQUIRE(index != economy::kNoNode);
    return tree.node(index);
}

void check_tree(const economy::Breakdown& tree, std::uint16_t code, std::int64_t delta) {
    CHECK(tree.root().code == code);
    CHECK(tree.root().unit == economy::Unit::Hundredths);
    CHECK(tree.total() == delta);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
}

}  // namespace

TEST_CASE("army front MIL-A6: exact neutral power, pressure, losses and fatigue") {
    const auto rules = ArmyRules::defaults();
    auto a = regiment(2000);
    a.commander = CharacterId(1);
    const auto b = regiment(1500);
    const auto front = northern_front();
    const auto before = a;
    CHECK(front_power(rules, a, 10) == 2058);
    CHECK(front_power(rules, b, 20) == 1343);
    CHECK(front_loss(rules, front, a) == Composition{22, 0, 0, 0});
    CHECK(front_loss(rules, front, b) == Composition{16, 0, 0, 0});

    const std::array<FrontForce, 1> one{{{&a, 10}}};
    economy::Breakdown pressure, fatigue;
    const auto single = front_month(rules, front, one, 740, &pressure, &fatigue);
    CHECK(single.defence == 1029);
    CHECK(single.next.enemy_x100 == 6000);
    CHECK(single.next.pressure_x100 == 4899);
    CHECK(single.next.losses_month == 22);
    CHECK(single.next.fatigue_x100 == 375);
    CHECK(single.crossed == 0);
    check_tree(pressure, front_term::kPressure, -101);
    CHECK(term(pressure, front_term::kAggression).value == 900);
    CHECK(term(pressure, front_term::kNoise).value == 28);
    CHECK(term(pressure, front_term::kDefence).value == -1029);
    check_tree(fatigue, front_term::kFatigue, 375);
    CHECK(term(fatigue, front_term::kTarget).value == 2502);

    const std::array<FrontForce, 2> both{{{&a, 10}, {&b, 20}}};
    const auto combined = front_month(rules, front, both, 740, &pressure, &fatigue);
    CHECK(combined.defence == 1700);
    CHECK(combined.next.pressure_x100 == 4228);
    CHECK(combined.next.losses_month == 38);
    CHECK(combined.next.fatigue_x100 == 375);
    CHECK(term(fatigue, front_term::kTarget).value == 2503);
    CHECK(term(fatigue, front_term::kFatiguePressure).value == 1000);
    CHECK(term(fatigue, front_term::kFatigueLosses).value == 3);
    check_tree(pressure, front_term::kPressure, -772);
    check_tree(fatigue, front_term::kFatigue, 375);
    CHECK(combined.next.state == front.state);
    CHECK(combined.next.state_since == front.state_since);
    CHECK(combined.next.call_since == front.call_since);
    CHECK(combined.next.front == front.front);
    CHECK(a == before);

    const auto empty = front_month(rules, front, {}, 740);
    CHECK(empty.defence == 0);
    CHECK(empty.next.pressure_x100 == 5928);
    CHECK(empty.next.losses_month == 0);
}

TEST_CASE("army front power shares the battle chain and ignores actual supply and enemy counters") {
    auto rules = ArmyRules::defaults();
    auto army = regiment(1600);
    army.comp[1] = 400;
    army.comp[2] = 100;
    army.comp[3] = 200;
    army.commander = CharacterId(1);
    army.supply_x100 = 0;
    const auto power = front_power(rules, army, 13);
    auto supplied = army;
    supplied.supply_x100 = rules.front_supply_x100;
    BattleContext context;
    context.martial[0] = 13;
    CHECK(power == estimate_battle(rules, supplied, Army{}, context).sides[0].power);
    army.supply_x100 = 10000;
    CHECK(front_power(rules, army, 13) == power);
    for (auto& terrain : rules.terrains)
        terrain.defence_pm = 2500;
    for (auto& terrain_class : rules.counter)
        for (auto& row : terrain_class)
            row.fill(2000);
    CHECK(front_power(rules, army, 13) == power);
    army.commander = {};
    CHECK(front_power(rules, army, 20) == front_power(rules, army, 0));
}

TEST_CASE("army front enemy pull, tension fatigue and noise use the configured rules") {
    auto rules = ArmyRules::defaults();
    auto front = northern_front();
    front.state = FrontState::Tension;
    front.fatigue_x100 = 2000;
    const auto step = front_month(rules, front, {}, 500);
    CHECK(step.next.enemy_x100 == 5700);
    CHECK(step.next.pressure_x100 == 5855);
    CHECK(step.next.fatigue_x100 == 1850);
    CHECK(front_month(rules, front, {}, 1000).next.pressure_x100 == 5795);
    CHECK(front_month(rules, front, {}, 999).next.pressure_x100 == 5914);
    CHECK(front_month(rules, front, {}, 173'999).next == front_month(rules, front, {}, 999).next);
    front.state = FrontState::War;
    front.enemy_x100 = 0;
    CHECK(front_month(rules, front, {}, 500).next.enemy_x100 == 600);
}

TEST_CASE("army front threshold crossings are hysteretic and exits do not signal") {
    auto rules = ArmyRules::defaults();
    rules.front_aggr = 0;
    rules.front_noise_x100 = 0;
    auto front = northern_front();
    const auto at = [&](std::int32_t pressure, std::int8_t band) {
        front.pressure_x100 = pressure;
        front.band = band;
        return front_month(rules, front, {}, 0);
    };
    CHECK(at(8000, 0).crossed == 1);
    CHECK(at(8000, 1).crossed == 0);
    CHECK(at(7501, 1).next.band == 1);
    CHECK(at(7500, 1).next.band == 0);
    CHECK(at(7500, 1).crossed == 0);
    CHECK(at(2000, 0).crossed == -1);
    CHECK(at(2000, -1).crossed == 0);
    CHECK(at(2499, -1).next.band == -1);
    CHECK(at(2500, -1).next.band == 0);
    CHECK(at(2500, -1).crossed == 0);
    CHECK(at(2000, 1).crossed == -1);
    CHECK(at(8000, -1).crossed == 1);
}

TEST_CASE("army front peace and truce only decay pressure and never spend their supplied roll") {
    const auto rules = ArmyRules::defaults();
    const auto army = regiment(2000);
    const std::array<FrontForce, 1> force{{{&army, 10}}};
    for (const auto state : {FrontState::Peace, FrontState::Truce}) {
        auto front = northern_front();
        front.state = state;
        front.pressure_x100 = 2200;
        front.fatigue_x100 = 3210;
        front.losses_month = 40;
        front.band = 1;
        economy::Breakdown pressure, fatigue;
        const auto step = front_month(rules, front, force, 0, &pressure, &fatigue);
        CHECK(step.next.pressure_x100 == 1980);
        CHECK(step.next.enemy_x100 == front.enemy_x100);
        CHECK(step.next.fatigue_x100 == front.fatigue_x100);
        CHECK(step.next.losses_month == 0);
        CHECK(step.next.band == 0);
        CHECK(step.crossed == 0);
        CHECK(step.defence == 0);
        CHECK(step.next == front_month(rules, front, force, std::numeric_limits<std::uint64_t>::max()).next);
        CHECK(front_loss(rules, front, army) == Composition{});
        check_tree(pressure, front_term::kPressure, -220);
        check_tree(fatigue, front_term::kFatigue, 0);
        CHECK(step.next.state_since == front.state_since);
        CHECK(step.next.call_since == front.call_since);
    }
}

TEST_CASE("army front pressure, fatigue and casualties cap with consistent explanations") {
    auto rules = ArmyRules::defaults();
    auto front = northern_front();
    front.pressure_x100 = 10000;
    economy::Breakdown pressure, fatigue;
    const auto high = front_month(rules, front, {}, 999, &pressure, &fatigue);
    CHECK(high.next.pressure_x100 == 10000);
    check_tree(pressure, front_term::kPressure, 0);
    CHECK(term(pressure, front_term::kClamp).value == -959);

    auto army = regiment(40000);
    const std::array<FrontForce, 1> forces{{{&army, 0}}};
    rules.front_loss_base_ppm = 1'000'000;
    rules.front_loss_pressure_ppm = 1'000'000;
    rules.front_fatigue_war_x100 = 10000;
    rules.front_fatigue_pressure_pm = 1000;
    rules.front_fatigue_losses_pm = 1000;
    rules.front_fatigue_pull_pm = 1000;
    CHECK(front_loss(rules, front, army) == army.comp);
    const auto low = front_month(rules, front, forces, 500, &pressure, &fatigue);
    CHECK(low.next.pressure_x100 == 0);
    CHECK(low.next.fatigue_x100 == 10000);
    CHECK(low.next.losses_month == 40000);
    check_tree(pressure, front_term::kPressure, -10000);
    check_tree(fatigue, front_term::kFatigue, 10000);

    rules = ArmyRules::defaults();
    army.comp = {1800, 100, 50, 50};
    front.pressure_x100 = 5000;
    CHECK(front_loss(rules, front, army) == distribute_losses(rules, army.comp, 22));
}
