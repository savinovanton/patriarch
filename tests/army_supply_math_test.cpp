#include "pat/sim/army/supply.hpp"

#include <doctest/doctest.h>

#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

const economy::BreakdownNode& term(const economy::Breakdown& tree, std::uint16_t code) {
    const auto index = tree.find(code);
    REQUIRE(index != economy::kNoNode);
    return tree.node(index);
}

void check_tree(const economy::Breakdown& tree, std::uint16_t code, std::int64_t total) {
    CHECK(tree.root().code == code);
    CHECK(tree.total() == total);
    CHECK(tree.children_sum(economy::kRootNode) == total);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
}

}  // namespace

TEST_CASE("army supply need: each branch truncates before the nonempty minimum") {
    auto rules = ArmyRules::defaults();
    CHECK(supply_need(rules, {}) == 0);
    CHECK(supply_need(rules, Composition{100, 200, 300, 400}) == 1020);
    CHECK(supply_need(rules, Composition{1, 1, 1, 1}) == 3);
    CHECK(supply_need(rules, Composition{0, 0, 0, 1}) == 1);
    for (auto& branch : rules.branches)
        branch.need = 600;
    CHECK(supply_need(rules, Composition{1, 1, 1, 1}) == 1);
    for (auto& branch : rules.branches)
        branch.need = 10000;
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    CHECK(supply_need(rules, Composition{max, max, max, max}) == 171798691800LL);
}

TEST_CASE("army supply limit: group bases then ordered terrain season relation and building steps") {
    auto rules = ArmyRules::defaults();
    rules.terrains[static_cast<std::size_t>(Terrain::Forest) - 1].supply_pm = 700;
    rules.seasons[8].supply_pm = 1200;
    const SupplySource source{14000, 400, 0, Terrain::Forest, 300, 250};
    economy::Breakdown limit, attrition;
    const auto pool = province_supply(rules, source, Date::from_ymd(1703, 9, 1), 4000, &limit, &attrition);
    // 4360 -> 3052 -> 3662 -> 1098 -> 1372: truncate at every multiplier.
    CHECK(pool.limit == 1372);
    CHECK(pool.cover_pm == 343);
    CHECK(pool.shortage_pm == 657);
    CHECK(pool.attrition_ppm == 5256);
    check_tree(limit, supply_term::kLimit, pool.limit);
    CHECK(limit.root().unit == economy::Unit::People);
    CHECK(term(limit, supply_term::kPeasants).value == 4200);
    CHECK(term(limit, supply_term::kTownsfolk).value == 160);
    CHECK(term(limit, supply_term::kCossacks).value == 0);
    CHECK(term(limit, supply_term::kTerrain).value == -1308);
    CHECK(term(limit, supply_term::kSeason).value == 610);
    CHECK(term(limit, supply_term::kRelation).value == -2564);
    CHECK(term(limit, supply_term::kBuildings).value == 274);
    check_tree(attrition, supply_term::kAttrition, pool.attrition_ppm);
    CHECK(attrition.root().unit == economy::Unit::Ppm);
    CHECK(term(attrition, supply_term::kDeficit).value == 5256);
    CHECK(term(attrition, supply_term::kWinter).value == 0);
    CHECK(province_supply(rules, SupplySource{1, 1, 1}, Date::from_ymd(1703, 9, 1), 1).limit == 0);
}

TEST_CASE("army supply: documented real province seasons and winter rate") {
    auto rules = ArmyRules::defaults();
    const SupplySource source{14000, 400, 0};
    CHECK(province_supply(rules, source, Date::from_ymd(1703, 9, 1), 4000).limit == 5232);
    const auto february = province_supply(rules, source, Date::from_ymd(1703, 2, 1), 4000);
    CHECK(february.limit == 3270);
    CHECK(february.cover_pm == 817);
    CHECK(february.shortage_pm == 183);
    CHECK(february.attrition_ppm == 2196);

    for (auto& season : rules.seasons)
        season.supply_pm = 1000;
    for (const int month : {1, 2, 3, 11, 12}) {
        CAPTURE(month);
        economy::Breakdown attrition;
        const auto pool = province_supply(
            rules, SupplySource{0, 20000, 0}, Date::from_ymd(1703, month, 1), 20000, nullptr, &attrition);
        const bool winter = month <= 2 || month == 12;
        CHECK(pool.attrition_ppm == (winter ? 7200 : 4800));
        CHECK(term(attrition, supply_term::kWinter).value == (winter ? 2400 : 0));
        CHECK(term(attrition, supply_term::kWinter).factor_permille == (winter ? 1500 : 1000));
        check_tree(attrition, supply_term::kAttrition, pool.attrition_ppm);
    }
}

TEST_CASE("army supply MIL-A3: day fourteen drains below threshold then loses exactly 96") {
    auto rules = ArmyRules::defaults();
    rules.seasons[6].supply_pm = 1000;
    const auto pool = province_supply(rules, SupplySource{0, 20000, 0}, Date::from_ymd(1703, 7, 1), 20000);
    CHECK(pool.limit == 8000);
    CHECK(pool.cover_pm == 400);
    CHECK(pool.shortage_pm == 600);
    CHECK(pool.attrition_ppm == 4800);
    Army army;
    army.comp = {20000, 0, 0, 0};
    army.supply_x100 = army.morale_x100 = 10000;
    const auto first = supply_step(rules, pool, army);
    CHECK(first.supply_x100 == 9640);
    CHECK(first.morale_x100 == 9820);
    CHECK(first.days_to_attrition == 14);
    CHECK(first.days_to_morale_50 == 28);
    CHECK(first.losses == Composition{});
    army.supply_x100 = 5680;
    CHECK(supply_step(rules, pool, army).losses == Composition{});
    army.supply_x100 = 5320;
    const auto fourteenth = supply_step(rules, pool, army);
    CHECK(fourteenth.supply_x100 == 4960);
    CHECK(fourteenth.days_to_attrition == 1);
    CHECK(fourteenth.losses == Composition{96, 0, 0, 0});
    army.supply_x100 = 5360;
    CHECK(supply_step(rules, pool, army).supply_x100 == 5000);
    CHECK(supply_step(rules, pool, army).losses == Composition{});
    army.supply_x100 = 0;
    army.comp = {1000, 1000, 1000, 1000};
    CHECK(supply_step(rules, pool, army).losses == Composition{5, 5, 4, 5});
}

TEST_CASE("army supply: no demand regeneration and threshold forecasts") {
    const auto rules = ArmyRules::defaults();
    const auto empty = province_supply(rules, {}, Date::from_ymd(1703, 7, 1), 0);
    CHECK(empty == SupplyPool{});
    CHECK(province_supply(rules, {}, Date::from_ymd(1703, 7, 1), -1) == empty);
    Army army;
    army.comp = {1, 0, 0, 0};
    army.supply_x100 = 9900;
    army.morale_x100 = 10000;
    const auto supplied = supply_step(rules, empty, army);
    CHECK(supplied.supply_x100 == 10000);
    CHECK(supplied.morale_x100 == 10000);
    CHECK(supplied.days_to_attrition == -1);
    CHECK(supplied.days_to_morale_50 == -1);
    SupplyPool tiny_shortage;
    tiny_shortage.shortage_pm = 1;
    CHECK(supply_step(rules, tiny_shortage, army).days_to_attrition == -1);
    army.supply_x100 = army.morale_x100 = 5000;
    CHECK(supply_step(rules, empty, army).days_to_attrition == 0);
    CHECK(supply_step(rules, empty, army).days_to_morale_50 == 0);
}

TEST_CASE("army supply: saturated winter attrition clamps stocks and consumes at most all men") {
    auto rules = ArmyRules::defaults();
    rules.supply_attr_max_ppm = 1000000;
    rules.supply_winter_pm = 3000;
    economy::Breakdown attrition;
    const auto pool = province_supply(rules, {}, Date::from_ymd(1703, 1, 1), 40000, nullptr, &attrition);
    CHECK(pool.attrition_ppm == 1000000);
    check_tree(attrition, supply_term::kAttrition, 1000000);
    Army army;
    army.comp = {10000, 10000, 10000, 10000};
    army.supply_x100 = army.morale_x100 = 1;
    const auto step = supply_step(rules, pool, army);
    CHECK(step.supply_x100 == 0);
    CHECK(step.morale_x100 == 0);
    CHECK(step.losses == army.comp);

    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    const auto large = province_supply(rules,
                                       SupplySource{max,
                                                    max,
                                                    max,
                                                    Terrain::Plain,
                                                    std::numeric_limits<std::int32_t>::max(),
                                                    std::numeric_limits<std::int32_t>::max()},
                                       Date::from_ymd(1703, 7, 1),
                                       std::numeric_limits<std::int64_t>::max());
    CHECK(large.limit == std::numeric_limits<std::int64_t>::max());
    CHECK(large.cover_pm == 1000);
    CHECK(large.shortage_pm == 0);
    CHECK(
        province_supply(rules, SupplySource{1000, 0, 0, Terrain::Plain, -1}, Date::from_ymd(1703, 7, 1), 100)
            .limit == 0);
    CHECK(province_supply(
              rules, SupplySource{1000, 0, 0, Terrain::Plain, 1000, -2000}, Date::from_ymd(1703, 7, 1), 100)
              .limit == 0);
}
