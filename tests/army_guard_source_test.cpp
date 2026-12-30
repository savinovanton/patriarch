#include "pat/sim/army/guard_source.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {
World guard_world(bool with_capital = true) {
    World world(Date::from_ymd(1703, 7, 1), 659);
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.create_dynasty(pat::core::StringId(10)) == DynastyId(0));
    for (std::uint32_t p = 0; p < 2; ++p) {
        REQUIRE(world.create_province(pat::core::StringId(100 + p),
                                      DynastyId(0),
                                      pat::core::Fixed32::from_int(100)) == ProvinceId(p));
    }
    REQUIRE(world.enable_army(with_capital ? ProvinceId(0) : ProvinceId{}));
    return world;
}

Army guard(std::uint32_t size = 1500, std::int32_t morale = 7500) {
    Army row;
    row.owner_kind = OwnerKind::Crown;
    row.tag = ArmyTag::Guard;
    row.pos_kind = PosKind::InProvince;
    row.province = row.home = ProvinceId(0);
    row.comp = {size, 0, 0, 0};
    row.morale_x100 = morale;
    row.supply_x100 = 10000;
    row.raised_on = Date::from_ymd(1703, 7, 1);
    return row;
}
}  // namespace

TEST_CASE("guard source: documented 1500 people and 75 morale give minus one point") {
    auto world = guard_world();
    REQUIRE(world.create_army(guard()).has_value());
    const auto summary = summarize_guard(world);
    CHECK(summary.present);
    CHECK(summary.size == 1500);
    CHECK(summary.morale_x100 == 7500);
    CHECK(summary.arrears_months == 0);
    const auto terms = guard_terms(ArmyRules::defaults(), summary);
    CHECK(terms.size_x100 == -250);
    CHECK(terms.morale_x100 == 150);
    CHECK(terms.pay_x100 == 0);
    CHECK(terms.total_x100() == -100);
}

TEST_CASE("guard source: only crown guards standing in the capital count") {
    auto world = guard_world();
    SUBCASE("no guard") {}
    SUBCASE("elsewhere") {
        auto row = guard();
        row.province = ProvinceId(1);
        REQUIRE(world.create_army(row).has_value());
    }
    SUBCASE("on an edge leaving the capital") {
        auto row = guard();
        row.pos_kind = PosKind::OnEdge;
        row.to = ProvinceId(1);
        row.arrive_on = Date::from_ymd(1703, 7, 2);
        REQUIRE(world.create_army(row).has_value());
    }
    SUBCASE("house army") {
        auto row = guard();
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = DynastyId(0);
        CHECK_FALSE(world.create_army(row).has_value());
        row.tag = ArmyTag::Regular;  // Guards are structurally restricted to crown ownership.
        REQUIRE(world.create_army(row).has_value());
    }
    SUBCASE("regular crown army") {
        auto row = guard();
        row.tag = ArmyTag::Regular;
        REQUIRE(world.create_army(row).has_value());
    }
    const auto summary = summarize_guard(world);
    CHECK_FALSE(summary.present);
    CHECK(summary.size == 0);
    CHECK(summary.morale_x100 == 0);
    CHECK(summary.arrears_months == 0);
    CHECK(guard_terms(ArmyRules::defaults(), summary).total_x100() == -1000);
}

TEST_CASE("guard source: disabled army and missing capital have no guard") {
    World disabled(Date::from_ymd(1703, 7, 1), 659);
    CHECK_FALSE(summarize_guard(disabled).present);
    const auto without_capital = guard_world(false);
    CHECK_FALSE(summarize_guard(without_capital).present);
}

TEST_CASE("guard source: split guards use weighted morale and maximum arrears") {
    auto world = guard_world();
    auto first = guard(1000, 6000);
    first.pay_arrears_months = 2;
    auto second = guard(3000, 8000);
    second.pay_arrears_months = 1;
    REQUIRE(world.create_army(first).has_value());
    REQUIRE(world.create_army(second).has_value());
    auto elsewhere = guard(10000, 0);
    elsewhere.province = ProvinceId(1);
    elsewhere.pay_arrears_months = 3;
    REQUIRE(world.create_army(elsewhere).has_value());
    const auto summary = summarize_guard(world);
    CHECK(summary.present);
    CHECK(summary.size == 4000);
    CHECK(summary.morale_x100 == 7500);
    CHECK(summary.arrears_months == 2);
    CHECK(guard_terms(ArmyRules::defaults(), summary).pay_x100 == -800);
}

TEST_CASE("guard terms: size and arrears limits use wide intermediates") {
    const auto rules = ArmyRules::defaults();
    CHECK(guard_terms(rules, {true, 0, 7000, 0}).size_x100 == -1000);
    CHECK(guard_terms(rules, {true, 2000, 7000, 0}).size_x100 == 0);
    CHECK(guard_terms(rules, {true, 3000, 7000, 0}).size_x100 == 500);
    CHECK(guard_terms(rules, {true, std::numeric_limits<std::uint32_t>::max(), 7000, 0}).size_x100 == 500);
    CHECK(guard_terms(rules, {true, 2000, 0, 0}).morale_x100 == -2100);
    CHECK(guard_terms(rules, {true, 2000, 10000, 0}).morale_x100 == 900);
    for (std::uint8_t arrears = 0; arrears < 5; ++arrears) {
        const auto expected = arrears < 3 ? -400 * arrears : -1200;
        CHECK(guard_terms(rules, {true, 2000, 7000, arrears}).pay_x100 == expected);
    }
    CHECK(guard_terms(rules, {true, 2000, 7000, 255}).pay_x100 == -1200);
    CHECK(guard_terms(rules, {true, 1999, 6999, 0}).total_x100() == -1);
}

TEST_CASE("guard terms: configured rules control every variable term") {
    auto rules = ArmyRules::defaults();
    rules.guard_target_size = 1000;
    rules.guard_morale_pivot_x100 = 6000;
    rules.guard_morale_slope = 500;
    rules.guard_pay_step_x100 = 250;
    rules.guard_absent_x100 = -1700;
    const auto terms = guard_terms(rules, {true, 1250, 6500, 2});
    CHECK(terms.size_x100 == 250);
    CHECK(terms.morale_x100 == 250);
    CHECK(terms.pay_x100 == -500);
    CHECK(terms.total_x100() == 0);
    const auto absent = guard_terms(rules, {false, 1250, 6500, 2});
    CHECK(absent.size_x100 == -1700);
    CHECK(absent.morale_x100 == 0);
    CHECK(absent.pay_x100 == 0);
    CHECK(absent.total_x100() == -1700);
}
