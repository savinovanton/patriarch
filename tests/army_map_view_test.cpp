#include "pat/game/army_map_view.hpp"
#include "pat/sim/army/supply.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using test::army::MovementFixture;

void foreign_territory(MovementFixture& f) {
    for (std::uint32_t p = 1; p < 5; ++p)
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
}

ArmyId foreign_army(MovementFixture& f, ProvinceId province, std::uint32_t people) {
    auto unit = *f.world.find_army(f.id);
    unit.owner = DynastyId(1);
    unit.pos_kind = PosKind::InProvince;
    unit.to = {};
    unit.arrive_on = kNoDate;
    unit.province = unit.home = province;
    unit.comp = {people, 0, 0, 0};
    const auto id = f.world.create_army(unit);
    REQUIRE(id);
    return *id;
}

Fortress fortress(ProvinceId province) {
    Fortress fort;
    fort.province = province;
    fort.level = 2;
    fort.holder = FortHolder::Rebels;
    fort.garrison = fort.garrison_max = 400;
    fort.wall_pm = 500;
    fort.stores_days = 90;
    return fort;
}
}  // namespace

TEST_CASE("Army map view groups exact visible stacks and remaps all map ids") {
    MovementFixture f;
    foreign_territory(f);
    auto support = *f.world.find_army(f.id);
    support.comp = {700, 100, 20, 30};
    const auto support_id = f.world.create_army(support);
    REQUIRE(support_id);
    const auto nearby = foreign_army(f, ProvinceId(1), 900);
    const auto hidden = foreign_army(f, ProvinceId(3), 8000);
    REQUIRE(f.world.set_fortress(fortress(ProvinceId(1))));
    REQUIRE(f.world.set_fortress(fortress(ProvinceId(3))));
    Siege siege;
    siege.province = ProvinceId(1);
    siege.besieger_kind = OwnerKind::Dynasty;
    siege.besieger = DynastyId(1);
    siege.lead_army = nearby;
    siege.started = f.world.today();
    siege.progress_pm = 420;
    siege.stage = SiegeStage::Breached;
    REQUIRE(f.world.add_siege(siege));
    const std::array<ProvinceId, 5> mapping{{{}, ProvinceId(3), ProvinceId(1), ProvinceId(0), ProvinceId(2)}};
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto view = pat::game::build_map_markers_view(test::army::view_context(f), 4, mapping);
    REQUIRE(view.available);
    REQUIRE(view.stacks.size() == 2);
    const auto own = std::ranges::find(view.stacks, true, &ui::ArmyMapStackView::own);
    REQUIRE(own != view.stacks.end());
    CHECK(own->map_province == 3);
    CHECK(own->armies == std::vector<std::uint32_t>{f.id, *support_id});
    CHECK(own->composition == std::array<std::uint64_t, 4>{2700, 100, 20, 30});
    CHECK(own->people == 2850);
    const auto other = std::ranges::find(view.stacks, false, &ui::ArmyMapStackView::own);
    REQUIRE(other != view.stacks.end());
    CHECK(other->map_province == 2);
    CHECK(other->armies == std::vector<std::uint32_t>{nearby});
    CHECK(std::ranges::none_of(view.stacks, [&](const auto& row) {
        return std::ranges::find(row.armies, hidden) != row.armies.end();
    }));
    REQUIRE(view.provinces.size() == 2);
    CHECK(view.provinces[0].map_province == 2);
    REQUIRE(view.provinces[0].fortress);
    CHECK(view.provinces[0].fortress->wall_pm == 500);
    REQUIRE(view.provinces[0].siege);
    CHECK(view.provinces[0].siege->progress_pm == 420);
    CHECK(view.provinces[0].siege->breached);
    CHECK(view.provinces[1].map_province == 3);
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
}

TEST_CASE("Army map view exposes only own routes and uses remapped path and edge endpoints") {
    MovementFixture f;
    foreign_territory(f);
    Orders orders;
    orders.army = f.id;
    orders.count = 1;
    orders.items[0] = {OrderKind::Move, ProvinceId(2)};
    orders.path_len = 2;
    orders.path_pos = 1;
    orders.path = {1, 2};
    REQUIRE(f.world.set_army_orders(orders));
    REQUIRE(f.world.march_army(f.id, ProvinceId(1), f.world.today() + 2));
    const auto other = foreign_army(f, ProvinceId(1), 900);
    orders.army = other;
    orders.path_len = 1;
    orders.path_pos = 0;
    orders.path = {2};
    REQUIRE(f.world.set_army_orders(orders));
    const std::array<ProvinceId, 5> mapping{{{}, ProvinceId(3), ProvinceId(1), ProvinceId(0), ProvinceId(2)}};
    const auto view = pat::game::build_map_markers_view(test::army::view_context(f), 4, mapping);
    REQUIRE(view.routes.size() == 1);
    CHECK(view.routes.front().army == f.id);
    CHECK(view.routes.front().marching);
    CHECK(view.routes.front().map_provinces == std::vector<std::uint32_t>{3, 2, 4});
    CHECK_FALSE(view.routes.front().arrival.empty());
    orders.items[0].target = ProvinceId(3);
    orders.path = {3};
    REQUIRE(f.world.set_army_orders(orders));
    CHECK(pat::game::build_map_markers_view(test::army::view_context(f), 4, mapping) == view);
    // Missing map bindings truncate the arrow, rather than jumping over an unmapped endpoint.
    const std::array<ProvinceId, 4> incomplete{{{}, ProvinceId(0), ProvinceId(2), ProvinceId(3)}};
    CHECK(pat::game::build_map_markers_view(test::army::view_context(f), 3, incomplete).routes.empty());
}

TEST_CASE("Army map layers ignore hidden troop, fortress and order changes") {
    MovementFixture f;
    foreign_territory(f);
    REQUIRE(f.world.set_group_size(ProvinceId(0), economy::Group::Townsfolk, 20000) == 20000);
    const auto hidden = foreign_army(f, ProvinceId(3), 8000);
    const auto before = pat::game::build_map_markers_view(test::army::view_context(f), 5);
    auto changed = *f.world.find_army(hidden);
    changed.comp = {20000, 2000, 1000, 1000};
    changed.supply_x100 = 10;
    REQUIRE(f.world.update_army(changed));
    REQUIRE(f.world.set_fortress(fortress(ProvinceId(3))));
    Orders orders;
    orders.army = hidden;
    orders.count = 1;
    orders.items[0] = {OrderKind::Move, ProvinceId(2)};
    orders.path_len = 1;
    orders.path = {2};
    REQUIRE(f.world.set_army_orders(orders));
    CHECK(pat::game::build_map_markers_view(test::army::view_context(f), 5) == before);
    REQUIRE(before.provinces.size() == 2);
    const auto own = std::ranges::find(before.provinces, 1U, &ui::MilitaryMapProvinceView::map_province);
    REQUIRE(own != before.provinces.end());
    REQUIRE(own->supply);
    CHECK(own->supply->visible_need == supply_need(*f.config.army_rules, f.world.find_army(f.id)->comp));
    const auto pool = province_supply(f.world, *f.config.army_rules, *f.config.army_routes, ProvinceId(0));
    CHECK(own->supply->limit == pool.limit);
    CHECK(own->supply->cover_pm == pool.cover_pm);
    CHECK_FALSE(own->supply->scope.empty());
    CHECK(own->unrest_x100 == 0);
}

TEST_CASE("Army map view handles unavailable armies and unknown map bindings") {
    MovementFixture f;
    const std::array<ProvinceId, 3> unknown{{{}, ProvinceId(999), {}}};
    const auto view = pat::game::build_map_markers_view(test::army::view_context(f), 2, unknown);
    CHECK(view.available);
    CHECK(view.stacks.empty());
    CHECK(view.provinces.empty());
    auto invalid = test::army::view_context(f);
    invalid.viewer = {};
    CHECK_FALSE(pat::game::build_map_markers_view(invalid, 5).available);
}
