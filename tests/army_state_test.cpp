// E16-T02: the army tables of the World (docs/dev/army-model.md sections 4, 6.2 and 13): storage API,
// bounds, referential integrity, derived indexes, the structural invariants and the rule-dependent
// check_army_invariants(). Saving and hashing: tests/army_save_test.cpp (E16-T03).

#include "pat/core/fixed.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/tables.hpp"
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
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

constexpr std::uint32_t kDynasties = 4;

Date start() {
    return Date::from_ymd(1707, 10, 9);
}

World make_world() {
    World world(start(), 1707);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < kDynasties; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

World make_army_world() {
    World world = make_world();
    REQUIRE(world.enable_army(ProvinceId(0)));
    return world;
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

Owner crown() {
    return {OwnerKind::Crown, DynastyId()};
}

Owner house(std::uint32_t dynasty) {
    return {OwnerKind::Dynasty, DynastyId(dynasty)};
}

Owner rebels() {
    return {OwnerKind::Rebels, DynastyId()};
}

Army regular(Owner owner, std::uint32_t province, std::uint32_t infantry = 1000) {
    Army row;
    row.owner_kind = owner.kind;
    row.owner = owner.dynasty;
    row.tag = owner.kind == OwnerKind::Rebels ? ArmyTag::Insurgents : ArmyTag::Regular;
    row.pos_kind = PosKind::InProvince;
    row.province = ProvinceId(province);
    row.home = ProvinceId(province);
    row.comp = {infantry, 200, 0, 0};
    row.quality = 40;
    row.experience = 10;
    row.morale_x100 = 8000;
    row.supply_x100 = 10000;
    row.raised_on = start();
    return row;
}

ArmyId add(World& world, const Army& row) {
    const std::optional<ArmyId> id = world.create_army(row);
    REQUIRE(id.has_value());
    return *id;
}

void require_rule_valid(const World& world, const ArmyRules& rules = ArmyRules::defaults()) {
    const auto problems = check_army_invariants(world, rules);
    for (const auto& problem : problems) {
        MESSAGE(problem);
    }
    REQUIRE(problems.empty());
}

bool invariant_fails(const World& world, const std::string& prefix) {
    for (const std::string& problem : world.check_invariants()) {
        if (problem.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

Fortress rebel_fort(std::uint32_t province) {
    Fortress row;
    row.province = ProvinceId(province);
    row.level = 1;
    row.holder = FortHolder::Rebels;
    row.garrison = 300;
    row.garrison_max = 800;
    row.stores_days = 90;
    return row;
}

}  // namespace

TEST_CASE("army: a world without armies has the default state and keeps its hash") {
    World world = make_world();
    CHECK(world.army() == State{});
    CHECK(world.army_index() == Indexes{});
    CHECK_FALSE(world.army_enabled());
    CHECK(world.manpower(crown()) == 0);
    pat::test::require_valid(world);
    require_rule_valid(world);

    // Writers refuse while the armies are disabled; nothing changes.
    CHECK_FALSE(world.create_army(regular(crown(), 0)).has_value());
    CHECK_FALSE(world.set_fortress(rebel_fort(1)));
    CHECK(world.add_manpower(crown(), 500) == 0);
    CHECK(world.army() == State{});

    // Outside dynasty mode the armies cannot be enabled at all.
    World plain(start(), 1);
    CHECK_FALSE(plain.enable_army(ProvinceId()));
    CHECK(plain.army() == State{});

    // Since E16-T03 the tables are hashed (parts 50...56): enabling moves the meta, an army its table.
    const WorldHash before = world.compute_hash();
    CHECK(before.ext[50] == 0);
    REQUIRE(world.enable_army(ProvinceId(0)));
    CHECK_FALSE(world.enable_army(ProvinceId(0)));  // once
    CHECK(world.compute_hash().ext[50] != 0);
    CHECK(world.compute_hash().total != before.total);
    add(world, regular(crown(), 0));
    CHECK(world.compute_hash().ext[51] != 0);
    pat::test::require_valid(world);
}

TEST_CASE("army: create, move, march, remove and the derived indexes") {
    World world = make_army_world();
    const ArmyId a = add(world, regular(crown(), 1));
    const ArmyId b = add(world, regular(house(2), 1));
    const ArmyId c = add(world, regular(house(2), 2));
    CHECK(a == 1);
    CHECK(b == 2);
    CHECK(c == 3);
    CHECK(world.army().meta.next_army_id == 4);
    CHECK(world.armies_in(ProvinceId(1)) == std::vector<ArmyId>{a, b});
    CHECK(world.army_count(house(2)) == 2);
    CHECK(world.army_count(crown()) == 1);
    CHECK(world.army_index().contested.empty());

    // On an edge the army leaves the province index and enters `moving`.
    CHECK_FALSE(world.march_army(c, ProvinceId(2), start() + 3));  // to where it stands
    CHECK_FALSE(world.march_army(c, ProvinceId(3), start() - 1));  // arriving in the past
    REQUIRE(world.march_army(c, ProvinceId(3), start() + 3));
    CHECK(world.army_index().moving == std::vector<ArmyId>{c});
    CHECK(world.armies_in(ProvinceId(2)).empty());
    CHECK_FALSE(world.march_army(c, ProvinceId(1), start() + 3));  // already on an edge
    REQUIRE(world.move_army(c, ProvinceId(3)));
    CHECK(world.army_index().moving.empty());
    CHECK(world.armies_in(ProvinceId(3)) == std::vector<ArmyId>{c});
    pat::test::require_valid(world);

    // Rebels in a province with loyal armies make it contested.
    const ArmyId r = add(world, regular(rebels(), 1, 600));
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(1)});
    REQUIRE(world.move_army(r, ProvinceId(2)));
    CHECK(world.army_index().contested.empty());

    // Owner, tag, home and raising date are fixed.
    Army changed = *world.find_army(a);
    changed.owner_kind = OwnerKind::Dynasty;
    changed.owner = DynastyId(0);
    CHECK_FALSE(world.update_army(changed));
    changed = *world.find_army(a);
    changed.home = ProvinceId(2);
    CHECK_FALSE(world.update_army(changed));
    changed = *world.find_army(a);
    changed.morale_x100 = 4500;
    changed.flags = kArmyTraining;
    changed.ready_on = start() + 30;
    REQUIRE(world.update_army(changed));
    CHECK(world.find_army(a)->morale_x100 == 4500);

    // Removing drops the orders too; ids are not reused.
    Orders orders;
    orders.army = b;
    orders.count = 1;
    orders.items[0] = {OrderKind::Move, ProvinceId(3)};
    orders.path_len = 2;
    orders.path = {1, 3};
    REQUIRE(world.set_army_orders(orders));
    REQUIRE(world.remove_army(b));
    CHECK(world.find_army(b) == nullptr);
    CHECK(world.find_army_orders(b) == nullptr);
    CHECK_FALSE(world.remove_army(b));
    CHECK(add(world, regular(house(1), 1)) == 5);
    pat::test::require_valid(world);
    require_rule_valid(world);
}

TEST_CASE("army: rows with bad shapes or references are refused") {
    World world = make_army_world();
    const auto refused = [&](const Army& row) { return !world.create_army(row).has_value(); };

    Army row = regular(crown(), 0);
    row.province = ProvinceId(99);
    CHECK(refused(row));
    row = regular(house(9), 0);  // unknown house
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.owner = DynastyId(1);  // the crown has no house
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.owner_kind = OwnerKind::Bloc;  // M2
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.tag = ArmyTag::Insurgents;  // insurgents are rebels
    CHECK(refused(row));
    row = regular(house(1), 0);
    row.tag = ArmyTag::Guard;  // the guard is the crown's
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.comp = {};
    CHECK(refused(row));
    row.comp = {kMaxArmySize, 1, 0, 0};
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.morale_x100 = kMaxMoraleX100 + 1;
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.quality = 101;
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.pos_kind = PosKind::OnEdge;  // no target
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.pos_kind = PosKind::OnFront;
    row.front = 1;
    CHECK(refused(row));  // no front row
    row = regular(crown(), 0);
    row.flags = kArmyTraining;  // without a due date
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.tag = ArmyTag::Levy;  // without a term
    CHECK(refused(row));
    row.levy_until = start() + 90;
    CHECK_FALSE(refused(row));
    row = regular(crown(), 0);
    row.wins = 1;
    CHECK(refused(row));
    row = regular(crown(), 0);
    row.raised_on = start() + 1;
    CHECK(refused(row));
    CHECK(world.army().armies.size() == 1);
    pat::test::require_valid(world);
}

TEST_CASE("army: commanders are alive, lead one army and belong to the house") {
    World world = make_army_world();
    const CharacterId general = person(world, 0);
    const CharacterId stranger = person(world, 3);
    Army row = regular(house(1), 1);
    row.commander = stranger;  // not a member of house 1
    CHECK_FALSE(world.create_army(row).has_value());

    row = regular(crown(), 1);
    row.commander = general;
    const ArmyId a = add(world, row);
    const ArmyId b = add(world, regular(crown(), 1));
    CHECK_FALSE(world.assign_army_commander(b, general));  // leads a
    CHECK_FALSE(world.assign_army_commander(b, CharacterId(999)));
    REQUIRE(world.assign_army_commander(a, CharacterId()));
    REQUIRE(world.assign_army_commander(b, general));
    pat::test::require_valid(world);

    // A dead commander is allowed for one day (the daily systems react on the next one).
    REQUIRE(world.die(general, CauseOfDeath::War));
    pat::test::require_valid(world);
    CHECK_FALSE(world.assign_army_commander(a, general));
    (void)world.advance_day();
    pat::test::require_valid(world);
    (void)world.advance_day();
    CHECK(invariant_fails(world, "A-4"));
    REQUIRE(world.assign_army_commander(b, CharacterId()));
    pat::test::require_valid(world);
}

TEST_CASE("army: merging armies") {
    World world = make_army_world();
    const CharacterId general = person(world, 2);
    Army first = regular(house(2), 2, 1000);  // 1200 people
    first.quality = 50;
    first.morale_x100 = 9000;
    first.battles = 3;
    first.wins = 2;
    const ArmyId a = add(world, first);
    Army second = regular(house(2), 2, 600);  // 800 people
    second.quality = 25;
    second.morale_x100 = 4000;
    second.commander = general;
    second.pay_arrears_months = 2;
    second.flags = kArmyUnreliable;
    const ArmyId b = add(world, second);
    const ArmyId other = add(world, regular(house(1), 2));
    const ArmyId elsewhere = add(world, regular(house(2), 3));

    CHECK_FALSE(world.merge_armies(a, a));
    CHECK_FALSE(world.merge_armies(a, other));      // another side
    CHECK_FALSE(world.merge_armies(a, elsewhere));  // another province
    CHECK_FALSE(world.merge_armies(a, 99));

    REQUIRE(world.merge_armies(a, b));
    const Army* merged = world.find_army(a);
    REQUIRE(merged != nullptr);
    CHECK(merged->comp == Composition{1600, 400, 0, 0});
    CHECK(merged->quality == (50 * 1200 + 25 * 800) / 2000);
    CHECK(merged->morale_x100 == (9000 * 1200 + 4000 * 800) / 2000);
    CHECK(merged->commander == general);
    CHECK(merged->pay_arrears_months == 2);
    CHECK(merged->flags == kArmyUnreliable);
    CHECK(merged->battles == 3);
    CHECK(merged->wins == 2);
    CHECK(world.find_army(b) == nullptr);
    CHECK(world.armies_in(ProvinceId(2)) == std::vector<ArmyId>{a, other});

    // Not above the largest army of the engine.
    Army big = regular(house(2), 2, kMaxArmySize - 200);
    const ArmyId c = add(world, big);
    CHECK_FALSE(world.merge_armies(c, a));
    pat::test::require_valid(world);
    require_rule_valid(world);
}

TEST_CASE("army: the world limit of 300 armies") {
    World world = make_army_world();
    for (std::size_t i = 0; i < kMaxArmies; ++i) {
        add(world, regular(rebels(), static_cast<std::uint32_t>(i % kDynasties), 300));
    }
    CHECK_FALSE(world.create_army(regular(crown(), 0)).has_value());
    CHECK(world.army().armies.size() == kMaxArmies);
    pat::test::require_valid(world);
    // With the balance: 300 is the world limit itself, but the rebels may have only 40 (A-6).
    const auto problems = check_army_invariants(world, ArmyRules::defaults());
    REQUIRE(problems.size() == 1);
    CHECK(problems.front().starts_with("A-6: 300 rebel armies"));
}

TEST_CASE("army: the per-owner limits, the largest army and the levy term of the balance") {
    World world = make_army_world();
    ArmyRules rules = ArmyRules::defaults();
    rules.limits_dynasty = 1;
    rules.limits_crown = 1;
    rules.limits_max_size = 1000;
    add(world, regular(house(1), 1, 500));
    require_rule_valid(world, rules);
    add(world, regular(house(1), 1, 500));
    add(world, regular(crown(), 0, 500));
    add(world, regular(crown(), 0, 900));  // 1100 people
    Army levy = regular(house(2), 2, 300);
    levy.tag = ArmyTag::Levy;
    levy.levy_until = start() + 91;
    add(world, levy);
    pat::test::require_valid(world);  // the structure holds; the balance does not
    const auto problems = check_army_invariants(world, rules);
    CHECK(problems.size() == 4);  // the house, the crown, 1100 people, the levy of 91 days
}

TEST_CASE("army: orders") {
    World world = make_army_world();
    const ArmyId a = add(world, regular(crown(), 0));
    Orders row;
    row.army = a;
    row.count = 2;
    row.items[0] = {OrderKind::Move, ProvinceId(2)};
    row.items[1] = {OrderKind::Siege, ProvinceId(2)};
    row.path_len = 3;
    row.path_pos = 1;
    row.path = {0, 1, 2};
    REQUIRE(world.set_army_orders(row));
    CHECK(*world.find_army_orders(a) == row);

    Orders bad = row;
    bad.army = 77;
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.count = 0;
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.items[2] = {OrderKind::Move, ProvinceId(1)};  // hidden state past count
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.items[0].target = ProvinceId(40);
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.path_pos = 4;
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.path[1] = 0;  // the same province twice in a row
    CHECK_FALSE(world.set_army_orders(bad));
    bad = row;
    bad.path[2] = 9;  // no such province
    CHECK_FALSE(world.set_army_orders(bad));
    CHECK(*world.find_army_orders(a) == row);

    REQUIRE(world.clear_army_orders(a));
    CHECK_FALSE(world.clear_army_orders(a));
    pat::test::require_valid(world);
}

TEST_CASE("army: fortresses and sieges") {
    World world = make_army_world();
    const ArmyId crown_army = add(world, regular(crown(), 2));
    const ArmyId house_army = add(world, regular(house(2), 2));
    const ArmyId far_army = add(world, regular(crown(), 3));

    Fortress fort = rebel_fort(2);
    Fortress bad = fort;
    bad.garrison = 900;  // above the room
    CHECK_FALSE(world.set_fortress(bad));
    bad = fort;
    bad.level = 6;
    CHECK_FALSE(world.set_fortress(bad));
    REQUIRE(world.set_fortress(fort));

    Siege siege;
    siege.province = ProvinceId(2);
    siege.besieger_kind = OwnerKind::Crown;
    siege.lead_army = far_army;  // not at the fortress
    siege.started = start();
    CHECK_FALSE(world.add_siege(siege).has_value());
    siege.lead_army = house_army;  // another side
    CHECK_FALSE(world.add_siege(siege).has_value());
    siege.lead_army = crown_army;
    const std::optional<SiegeId> id = world.add_siege(siege);
    REQUIRE(id.has_value());
    CHECK(*id == 1);
    CHECK(world.find_siege_at(ProvinceId(2))->id == *id);
    CHECK_FALSE(world.add_siege(siege).has_value());  // one siege per province

    // The fortress keeps its holder and stays while besieged; the lead army stays at the siege.
    fort.holder = FortHolder::Owner;
    CHECK_FALSE(world.set_fortress(fort));
    CHECK_FALSE(world.remove_fortress(ProvinceId(2)));
    CHECK_FALSE(world.move_army(crown_army, ProvinceId(3)));
    CHECK_FALSE(world.remove_army(crown_army));

    // A merged lead army hands the siege over.
    const ArmyId second = add(world, regular(crown(), 2, 500));
    REQUIRE(world.merge_armies(second, crown_army));
    CHECK(world.find_siege(*id)->lead_army == second);

    Siege step = *world.find_siege(*id);
    step.progress_pm = 400;
    step.stage = SiegeStage::Breached;
    step.last_week = start();
    REQUIRE(world.update_siege(step));
    step.started = start() - 7;
    CHECK_FALSE(world.update_siege(step));  // the start is fixed
    pat::test::require_valid(world);

    REQUIRE(world.remove_siege(*id));
    REQUIRE(world.move_army(second, ProvinceId(3)));
    fort.holder = FortHolder::Owner;
    REQUIRE(world.set_fortress(fort));
    REQUIRE(world.remove_fortress(ProvinceId(2)));
    pat::test::require_valid(world);
}

TEST_CASE("army: the bounds of the fortresses and the sieges") {
    World world = make_army_world();
    for (std::uint32_t i = 0; i < 70; ++i) {
        REQUIRE(world.create_province(StringId(400 + i), DynastyId(0), Fixed32::from_int(10)).valid());
    }
    for (std::uint32_t p = 0; p < kMaxFortresses; ++p) {
        REQUIRE(world.set_fortress(rebel_fort(p)));
    }
    CHECK_FALSE(world.set_fortress(rebel_fort(static_cast<std::uint32_t>(kMaxFortresses))));
    for (std::uint32_t p = 0; p < kMaxSieges; ++p) {
        Siege siege;
        siege.province = ProvinceId(p);
        siege.besieger_kind = OwnerKind::Crown;
        siege.lead_army = add(world, regular(crown(), p));
        siege.started = start();
        REQUIRE(world.add_siege(siege).has_value());
    }
    Siege extra;
    extra.province = ProvinceId(static_cast<std::uint32_t>(kMaxSieges));
    extra.besieger_kind = OwnerKind::Crown;
    extra.lead_army = add(world, regular(crown(), static_cast<std::uint32_t>(kMaxSieges)));
    extra.started = start();
    CHECK_FALSE(world.add_siege(extra).has_value());
    pat::test::require_valid(world);
}

TEST_CASE("army: fronts, contributions and armies on a front") {
    World world = make_army_world();
    Front north;
    north.front = kNorthFront;
    north.state = FrontState::War;
    north.state_since = start();
    north.pressure_x100 = 5500;
    north.enemy_x100 = 6000;
    REQUIRE(world.set_front(north));
    Front bad = north;
    bad.front = 5;
    CHECK_FALSE(world.set_front(bad));
    bad = north;
    bad.band = 2;
    CHECK_FALSE(world.set_front(bad));

    FrontContribution contribution;
    contribution.front = kNorthFront;
    contribution.dynasty = DynastyId(1);
    contribution.points_x100 = 300;
    contribution.since = start();
    REQUIRE(world.set_front_contribution(contribution));
    contribution.front = 2;  // no such front
    CHECK_FALSE(world.set_front_contribution(contribution));
    CHECK(world.find_front_contribution(kNorthFront, DynastyId(1))->points_x100 == 300);

    Army row = regular(crown(), 0, 1500);
    row.pos_kind = PosKind::OnFront;
    row.front = kNorthFront;
    const ArmyId a = add(world, row);
    pat::test::require_valid(world);

    // Peace: the armies come back within a day.
    (void)world.advance_day();
    north.state = FrontState::Peace;
    north.state_since = world.today();
    REQUIRE(world.set_front(north));
    pat::test::require_valid(world);
    (void)world.advance_day();
    (void)world.advance_day();
    CHECK(invariant_fails(world, "A-10"));
    REQUIRE(world.move_army(a, ProvinceId(0)));
    REQUIRE(world.remove_front_contribution(kNorthFront, DynastyId(1)));
    pat::test::require_valid(world);
}

TEST_CASE("army: the ring of battle reports") {
    World world = make_army_world();
    BattleReport report;
    report.date = start();
    report.province = ProvinceId(1);
    report.kind = BattleKind::Field;
    report.roll = 999;
    report.p_win_pm = 640;
    report.sides[0].army = 0;
    report.sides[0].owner_kind = OwnerKind::Crown;
    report.sides[0].comp_before = {1000, 0, 0, 0};
    report.sides[0].losses = {120, 0, 0, 0};
    report.sides[1].owner_kind = OwnerKind::Rebels;
    report.sides[1].comp_before = {800, 100, 0, 0};
    report.sides[1].losses = {200, 20, 0, 0};

    BattleReport bad = report;
    bad.sides[1].losses[1] = 101;  // losses above the strength
    CHECK_FALSE(world.append_battle_report(bad).has_value());
    bad = report;
    bad.roll = 1000;
    CHECK_FALSE(world.append_battle_report(bad).has_value());
    bad = report;
    bad.sides[0].fate = CommanderFate::Killed;  // no commander
    CHECK_FALSE(world.append_battle_report(bad).has_value());
    bad = report;
    bad.sides[0].army = 5;  // never handed out
    CHECK_FALSE(world.append_battle_report(bad).has_value());

    for (std::size_t i = 0; i < kBattleLogRing + 3; ++i) {
        const std::optional<ReportSeq> seq = world.append_battle_report(report);
        REQUIRE(seq.has_value());
        CHECK(*seq == i + 1);
    }
    const auto& ring = world.army().battle_log;
    CHECK(ring.size() == kBattleLogRing);
    CHECK(ring.front().seq == 4);
    CHECK(ring.back().seq == kBattleLogRing + 3);
    pat::test::require_valid(world);
}

TEST_CASE("army: manpower of the crown and of the houses, cursors and monthly dates") {
    World world = make_world();
    REQUIRE(world.enable_economy(DynastyId(0)));
    REQUIRE(world.enable_army(ProvinceId()));
    CHECK(world.add_manpower(crown(), 1200) == 1200);
    CHECK(world.spend_manpower(crown(), 2000) == 1200);
    CHECK(world.manpower(crown()) == 0);
    CHECK(world.add_manpower(house(1), 700) == 700);
    CHECK(world.manpower(house(1)) == 700);
    CHECK(world.spend_manpower(house(1), 300) == 300);
    CHECK(world.manpower(house(1)) == 400);
    CHECK(world.add_manpower(rebels(), 10) == 0);
    CHECK(world.add_manpower(house(9), 10) == 0);

    // Cursors never run ahead of the economy journals.
    CHECK_FALSE(world.set_army_cursors(1, 0));
    CHECK(world.set_army_cursors(0, 0));
    CHECK(world.set_army_monthly_dates(start(), kNoDate));
    CHECK_FALSE(world.set_army_monthly_dates(start() - 31, kNoDate));  // backwards
    CHECK_FALSE(world.set_army_monthly_dates(kNoDate, start() + 1));   // the future
    CHECK(world.army().meta.last_upkeep == start());
    pat::test::require_valid(world);
}

TEST_CASE("army: the walks over the tables follow the ids, whatever the order of the writes") {
    const auto build = [](bool reversed) {
        World world = make_army_world();
        std::vector<ArmyId> ids;
        for (std::uint32_t i = 0; i < 12; ++i) {
            ids.push_back(add(world, regular(i % 3 == 0 ? rebels() : house(i % kDynasties), i % kDynasties)));
        }
        // Move them about in two different orders; the tables end up the same.
        for (std::size_t k = 0; k < ids.size(); ++k) {
            const ArmyId id = reversed ? ids[ids.size() - 1 - k] : ids[k];
            REQUIRE(world.move_army(id, ProvinceId(static_cast<std::uint32_t>((id * 7) % kDynasties))));
        }
        pat::test::require_valid(world);
        return world;
    };
    const World forward = build(false);
    const World backward = build(true);
    CHECK(forward.army() == backward.army());
    CHECK(forward.army_index() == backward.army_index());
    ArmyId previous = 0;
    for (const Army& a : forward.army().armies) {
        CHECK(a.id > previous);
        previous = a.id;
    }
    for (std::uint32_t p = 0; p < kDynasties; ++p) {
        const std::vector<ArmyId> here = forward.armies_in(ProvinceId(p));
        CHECK(std::ranges::is_sorted(here));
    }
}
