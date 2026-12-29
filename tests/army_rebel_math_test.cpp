#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/army/rebel_terms.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

TEST_CASE("rebel muster: MIL-A8 truncates share before people and branches") {
    const auto forces = revolt_forces(ArmyRules::defaults(), {12000, 800, 1600}, 82, 420'019);
    CHECK(forces.comp == Composition{51, 79, 0, 388});
    CHECK(army_size(forces.comp) == 518);
    CHECK(forces.quality == 29);
    economy::Breakdown explanation;
    CHECK(revolt_size(ArmyRules::defaults(), {12000, 800, 1600}, 82, &explanation) == 518);
    REQUIRE(explanation.size() == 3);
    CHECK(explanation.is_consistent());
    CHECK(explanation.node(0).code == rebel_term::kSize);
    CHECK(explanation.node(0).unit == economy::Unit::People);
    CHECK(explanation.node(0).value == 518);
    CHECK(explanation.node(1).code == rebel_term::kPopulation);
    CHECK(explanation.node(1).value == 14400);
    CHECK(explanation.node(2).code == rebel_term::kShare);
    CHECK(explanation.node(2).factor_permille == 36);
}

TEST_CASE("rebel muster: zero population and unrest threshold") {
    const auto rules = ArmyRules::defaults();
    CHECK(army_size(revolt_forces(rules, {}, 100, 999'999).comp) == 0);
    for (const auto unrest : {std::numeric_limits<std::int32_t>::min(), 0, 74}) {
        const auto forces = revolt_forces(rules, {10000, 0, 0}, unrest, 999'999);
        CHECK(army_size(forces.comp) == 0);
        CHECK(forces.quality == 0);
    }
    CHECK(army_size(revolt_forces(rules, {10000, 0, 0}, 75, 0).comp) == 200);
    CHECK(army_size(revolt_forces(rules, {10000, 0, 0}, 100, 0).comp) == 800);
    CHECK(army_size(revolt_forces(rules, {10000, 0, 0}, std::numeric_limits<std::int32_t>::max(), 0).comp) ==
          800);
}

TEST_CASE("rebel muster: supplied rules control threshold shares composition quality and cap") {
    auto rules = ArmyRules::defaults();
    rules.rebels_unrest_start = 50;
    rules.rebels_share_min = 100;
    rules.rebels_share_max = 300;
    rules.rebels_infantry_pm = 200;
    rules.rebels_cavalry_max_pm = 100;
    rules.rebels_cavalry_noise_divisor = 20;
    rules.rebels_quality_base = 30;
    rules.rebels_quality_range = 5;
    CHECK(army_size(revolt_forces(rules, {7000, 1000, 2000}, 49, 0).comp) == 0);
    const auto forces = revolt_forces(rules, {7000, 1000, 2000}, 75, 800'014);
    CHECK(forces.comp == Composition{400, 280, 0, 1320});
    CHECK(forces.quality == 34);
    rules.limits_max_size = 1001;
    CHECK(revolt_forces(rules, {7000, 1000, 2000}, 75, 800'014).comp == Composition{200, 140, 0, 661});
}

TEST_CASE("rebel muster: full unsigned populations cannot overflow or exceed the army cap") {
    const auto rules = ArmyRules::defaults();
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    const auto roll = std::numeric_limits<std::uint64_t>::max();
    for (const auto peasants : {0U, max}) {
        for (const auto townsfolk : {0U, max}) {
            for (const auto cossacks : {0U, max}) {
                const auto forces = revolt_forces(rules, {peasants, townsfolk, cossacks}, 100, roll);
                CHECK(army_size(forces.comp) == (peasants || townsfolk || cossacks ? 40000 : 0));
                CHECK(forces.comp[2] == 0);
                CHECK(forces.quality <= 29);
            }
        }
    }
    CHECK(revolt_forces(rules, {0, 0, max}, 100, 999'999).comp == Composition{4000, 15960, 0, 20040});
}

TEST_CASE("rebel population: reads only eligible province groups") {
    World world(Date::from_ymd(1703, 1, 1), 7);
    const auto owner = world.create_dynasty(pat::core::StringId(1));
    const auto province = world.create_province(pat::core::StringId(2), owner, pat::core::Fixed32{});
    CHECK(revolt_population(world, province).peasants == 0);
    REQUIRE(world.enable_economy());
    (void)world.set_group_size(province, economy::Group::Peasants, 12000);
    (void)world.set_group_size(province, economy::Group::Townsfolk, 800);
    (void)world.set_group_size(province, economy::Group::Cossacks, 1600);
    (void)world.set_group_size(province, economy::Group::Nobility, 1000);
    const auto population = revolt_population(world, province);
    CHECK(population.peasants == 12000);
    CHECK(population.townsfolk == 800);
    CHECK(population.cossacks == 1600);
    CHECK(revolt_population(world, ProvinceId()).peasants == 0);
    CHECK(revolt_population(world, ProvinceId(999)).cossacks == 0);
}
