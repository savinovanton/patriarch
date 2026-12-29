#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

Date start() {
    return Date::from_ymd(1703, 7, 1);
}

World make_world(bool shared_treasury = false) {
    World world(start(), 656);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t d = 0; d < 2; ++d)
        REQUIRE(world.create_dynasty(pat::core::StringId(10 + d)) == DynastyId(d));
    for (std::uint32_t p = 0; p < 8; ++p)
        REQUIRE(world.create_province(pat::core::StringId(100 + p),
                                      DynastyId(0),
                                      pat::core::Fixed32::from_int(100)) == ProvinceId(p));
    REQUIRE(world.enable_economy(shared_treasury ? DynastyId(0) : DynastyId{}));
    REQUIRE(world.enable_army(ProvinceId(0)));
    return world;
}

Army regular() {
    Army army;
    army.owner_kind = OwnerKind::Dynasty;
    army.owner = DynastyId(0);
    army.tag = ArmyTag::Regular;
    army.pos_kind = PosKind::InProvince;
    army.province = army.home = ProvinceId(0);
    army.comp = {1800, 200, 0, 0};
    army.quality = 55;
    army.morale_x100 = 8000;
    army.supply_x100 = 9000;
    army.raised_on = start();
    return army;
}

void fort(World& world, std::uint32_t province, std::uint8_t level, FortHolder holder = FortHolder::Owner) {
    Fortress row;
    row.province = ProvinceId(province);
    row.level = level;
    row.holder = holder;
    row.garrison = row.garrison_max = 400;
    row.stores_days = 90;
    REQUIRE(world.set_fortress(row));
}

const economy::BreakdownNode& term(const economy::Breakdown& tree, std::uint16_t code) {
    const auto index = tree.find(code);
    REQUIRE(index != economy::kNoNode);
    return tree.node(index);
}

void check_tree(const economy::Breakdown& tree, economy::Kopecks total) {
    CHECK(tree.root().code == upkeep_term::kTotal);
    CHECK(tree.root().unit == economy::Unit::Kopecks);
    CHECK(tree.total() == total);
    CHECK(tree.children_sum(economy::kRootNode) == total);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
}

}  // namespace

TEST_CASE("army upkeep MIL-A5: documented regiment costs 104850 kopecks") {
    const auto rules = ArmyRules::defaults();
    auto army = regular();
    economy::Breakdown tree;
    CHECK(army_upkeep(rules, army, &tree) == 104850);
    check_tree(tree, 104850);
    CHECK(term(tree, upkeep_term::kInfantry).value == 72000);
    CHECK(term(tree, upkeep_term::kCavalry).value == 18000);
    CHECK(term(tree, upkeep_term::kArtillery).value == 0);
    CHECK(term(tree, upkeep_term::kIrregular).value == 0);
    CHECK(term(tree, upkeep_term::kQuality).value == 14850);
    CHECK(term(tree, upkeep_term::kQuality).factor_permille == 1165);

    for (const auto position : {PosKind::InProvince, PosKind::OnEdge, PosKind::OnFront}) {
        army.pos_kind = position;
        army.flags = kArmyTraining | kArmyResting;
        CHECK(army_upkeep(rules, army) == 104850);
    }
    army.tag = ArmyTag::Levy;
    CHECK(army_upkeep(rules, army, &tree) == 0);
    check_tree(tree, 0);
    army.tag = ArmyTag::Insurgents;
    army.owner_kind = OwnerKind::Rebels;
    army.owner = {};
    CHECK(army_upkeep(rules, army, &tree) == 0);
    check_tree(tree, 0);
}

TEST_CASE("army upkeep: sum branch bases before quality and keep wide integer products") {
    auto rules = ArmyRules::defaults();
    auto army = regular();
    for (auto& branch : rules.branches)
        branch.upkeep_kop = 1;
    army.comp = {2, 2, 2, 2};
    economy::Breakdown tree;
    CHECK(army_upkeep(rules, army, &tree) == 9);  // floor(8 * 1165 / 1000), not four times floor(2.33).
    check_tree(tree, 9);
    CHECK(term(tree, upkeep_term::kQuality).value == 1);
    for (auto& branch : rules.branches)
        branch.upkeep_kop = 1000000;
    rules.upkeep_quality_factor = 100;
    army.comp = {10000, 10000, 10000, 10000};
    army.quality = 100;
    CHECK(army_upkeep(rules, army, &tree) == 440000000000LL);
    check_tree(tree, 440000000000LL);

    // The product exceeds int64, but its scaled result still fits.
    army.comp.fill(UINT32_MAX);
    CHECK(army_upkeep(rules, army, &tree) == 188978560980000000LL);
    check_tree(tree, 188978560980000000LL);
}

TEST_CASE(
    "army account upkeep: ownership charges own armies and fortresses, excluding allies rebels and levies") {
    auto world = make_world();
    const auto rules = ArmyRules::defaults();
    auto army = regular();
    REQUIRE(world.create_army(army));
    army.owner = DynastyId(1);  // Allied visitor in the same province pays its own bill.
    REQUIRE(world.create_army(army));
    army.owner_kind = OwnerKind::Crown;
    army.owner = {};
    army.tag = ArmyTag::Guard;
    REQUIRE(world.create_army(army));
    army.owner_kind = OwnerKind::Rebels;
    army.tag = ArmyTag::Insurgents;
    REQUIRE(world.create_army(army));
    army = regular();
    army.tag = ArmyTag::Levy;
    army.levy_until = start() + 90;
    REQUIRE(world.create_army(army));

    world.set_province_owner(ProvinceId(1), DynastyId(1));
    REQUIRE(world.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Crown));
    REQUIRE(world.set_province_owner_kind(ProvinceId(4), economy::OwnerKind::Church));
    REQUIRE(world.set_province_owner_kind(ProvinceId(5), economy::OwnerKind::Free));
    REQUIRE(world.set_province_owner_kind(ProvinceId(6), economy::OwnerKind::Unowned));
    fort(world, 0, 2);
    fort(world, 1, 1);
    fort(world, 2, 3);
    fort(world, 3, 5, FortHolder::Rebels);
    fort(world, 4, 5);
    fort(world, 5, 5);
    fort(world, 6, 5);
    fort(world, 7, 0);  // Level zero is free even with a garrison.

    const auto before = world.compute_hash();
    economy::Breakdown tree;
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(0)), &tree) == 119850);
    check_tree(tree, 119850);
    CHECK(term(tree, upkeep_term::kFortresses).value == 15000);
    CHECK(term(tree, upkeep_term::kQuality).value == 14850);
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(1))) == 110850);
    CHECK(account_upkeep(world, rules, economy::AccountRef::crown()) == 134850);
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(99)), &tree) == 0);
    check_tree(tree, 0);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("army account upkeep: all fortress levels use the approved table") {
    auto world = make_world();
    const auto rules = ArmyRules::defaults();
    for (std::uint8_t level = 0; level <= kMaxFortressLevel; ++level)
        fort(world, level, level);
    economy::Breakdown tree;
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(0)), &tree) == 211000);
    check_tree(tree, 211000);
    CHECK(term(tree, upkeep_term::kFortresses).value == 211000);
}

TEST_CASE("army account upkeep: truncate each army before aggregation and separate a shared treasury") {
    auto world = make_world(true);
    auto rules = ArmyRules::defaults();
    for (auto& branch : rules.branches)
        branch.upkeep_kop = 1;
    auto army = regular();
    army.comp = {1, 1, 1, 1};
    REQUIRE(world.create_army(army));
    REQUIRE(world.create_army(army));
    army.owner_kind = OwnerKind::Crown;
    army.owner = {};
    army.comp = {1000, 0, 0, 0};
    REQUIRE(world.create_army(army));
    REQUIRE(world.resolve_account(economy::AccountRef::crown()) ==
            world.resolve_account(economy::AccountRef::of(DynastyId(0))));
    economy::Breakdown tree;
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(0)), &tree) == 8);
    check_tree(tree, 8);
    CHECK(term(tree, upkeep_term::kInfantry).value == 2);
    CHECK(term(tree, upkeep_term::kQuality).value == 0);
    CHECK(account_upkeep(world, rules, economy::AccountRef::crown()) == 1165);
}

TEST_CASE("army account upkeep: absent army or economy state has no cost") {
    World world(start(), 656);
    const auto rules = ArmyRules::defaults();
    economy::Breakdown tree;
    CHECK(account_upkeep(world, rules, economy::AccountRef::crown(), &tree) == 0);
    check_tree(tree, 0);
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.create_dynasty(pat::core::StringId(1)) == DynastyId(0));
    REQUIRE(world.create_province(pat::core::StringId(2), DynastyId(0), pat::core::Fixed32::from_int(100)) ==
            ProvinceId(0));
    REQUIRE(world.enable_army(ProvinceId(0)));
    REQUIRE(world.create_army(regular()));
    CHECK(account_upkeep(world, rules, economy::AccountRef::of(DynastyId(0)), &tree) == 0);
    check_tree(tree, 0);
}
