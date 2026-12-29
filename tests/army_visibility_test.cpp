#include "pat/sim/visibility.hpp"

#include "army_route_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::StringId;
using pat::test::army::MovementFixture;

const Owner house{OwnerKind::Dynasty, DynastyId(0)};
const Owner crown{OwnerKind::Crown, DynastyId{}};

void limit_house_land(World& world) {
    for (std::uint32_t p = 1; p < world.provinces().size(); ++p) {
        world.set_province_owner(ProvinceId(p), DynastyId(1));
    }
}
}  // namespace

TEST_CASE("Army visibility preserves own units and denies foreign fronts") {
    MovementFixture f;
    limit_house_land(f.world);
    Army row = *f.world.find_army(f.id);
    row.pos_kind = PosKind::OnFront;
    row.province = ProvinceId{};
    CHECK(army_visible(f.world, house, row));
    CHECK(army_visible(f.world, DynastyId(0), row));
    row.owner = DynastyId(1);
    row.province = ProvinceId(0);
    CHECK_FALSE(army_visible(f.world, house, row));

    row.owner_kind = OwnerKind::Crown;
    row.owner = DynastyId{};
    CHECK(army_visible(f.world, crown, row));
    CHECK_FALSE(army_visible(f.world, house, row));
    row.owner_kind = OwnerKind::Dynasty;
    row.owner = DynastyId(0);
    CHECK_FALSE(army_visible(f.world, crown, row));
}

TEST_CASE("Army visibility without graph reveals only own units and local rebels") {
    MovementFixture f;
    limit_house_land(f.world);
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(3), economy::OwnerKind::Crown));
    Army row = *f.world.find_army(f.id);
    row.owner = DynastyId(1);
    CHECK_FALSE(army_visible(f.world, house, row));
    row.owner_kind = OwnerKind::Rebels;
    row.owner = DynastyId{};
    CHECK(army_visible(f.world, house, row));
    CHECK_FALSE(army_visible(f.world, crown, row));
    row.province = ProvinceId(3);
    CHECK(army_visible(f.world, crown, row));
    CHECK_FALSE(army_visible(f.world, house, row));
    row.province = ProvinceId(1);
    CHECK_FALSE(army_visible(f.world, crown, row));
    CHECK_FALSE(army_visible(f.world, house, row));
    CHECK(owns_army_province(f.world, crown, ProvinceId(3)));
    CHECK_FALSE(owns_army_province(f.world, crown, ProvinceId(1)));
    CHECK(army_province_visible(f.world, house, ProvinceId(0)));
    CHECK_FALSE(army_province_visible(f.world, house, ProvinceId(1)));
}

TEST_CASE("Army sight follows adjacent definition keys for crown and houses") {
    MovementFixture f;
    limit_house_land(f.world);
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(3), economy::OwnerKind::Crown));
    const auto built =
        ProvinceGraph::build({{StringId(103), 0, 0},
                              {StringId(101), 0, 0},
                              {StringId(100), 0, 0},
                              {StringId(104), 0, 0},
                              {StringId(102), 0, 0}},
                             {{2, 1, 20, Road::None}, {1, 4, 20, Road::None}, {4, 0, 20, Road::None}});
    REQUIRE(built);
    const auto* graph = &built.value();
    Army row = *f.world.find_army(f.id);
    row.owner = DynastyId(1);
    for (std::uint32_t p = 0; p < 5; ++p) {
        row.province = ProvinceId(p);
        CHECK(army_visible(f.world, house, row, graph) == (p <= 1));
        CHECK(army_visible(f.world, DynastyId(0), row, graph) == (p <= 1));
        CHECK(army_visible(f.world, crown, row, graph) == (p == 2 || p == 3));
        CHECK(army_province_visible(f.world, house, row.province, graph) == (p <= 1));
        CHECK(army_province_visible(f.world, crown, row.province, graph) == (p == 2 || p == 3));
    }
    // Hidden army details cannot grant sight of its distant location.
    row.province = ProvinceId(4);
    row.comp = {9999, 9999, 9999, 9999};
    row.quality = 99;
    row.home = ProvinceId(0);
    CHECK_FALSE(army_visible(f.world, house, row, graph));
    CHECK_FALSE(army_visible(f.world, crown, row, graph));
    row.province = ProvinceId(1);
    row.pos_kind = PosKind::OnFront;
    CHECK_FALSE(army_visible(f.world, house, row, graph));
    f.world.set_province_owner(ProvinceId(0), DynastyId(1));
    CHECK_FALSE(army_province_visible(f.world, house, ProvinceId(1), graph));
    REQUIRE(f.world.set_province_owner_kind(ProvinceId(3), economy::OwnerKind::Church));
    CHECK_FALSE(army_province_visible(f.world, crown, ProvinceId(2), graph));
}

TEST_CASE("Army visibility rejects unknown viewers and provinces") {
    MovementFixture f;
    Army row = *f.world.find_army(f.id);
    for (const Owner viewer : {Owner{},
                               Owner{OwnerKind::Rebels, DynastyId{}},
                               Owner{OwnerKind::Bloc, DynastyId{}},
                               Owner{static_cast<OwnerKind>(255), DynastyId{}},
                               Owner{OwnerKind::Dynasty, DynastyId{}},
                               Owner{OwnerKind::Dynasty, DynastyId(999)},
                               Owner{OwnerKind::Crown, DynastyId(0)}}) {
        CHECK_FALSE(owns_army_province(f.world, viewer, ProvinceId(0)));
        CHECK_FALSE(army_province_visible(f.world, viewer, ProvinceId(0)));
        CHECK_FALSE(army_visible(f.world, viewer, row));
    }
    for (const ProvinceId province : {ProvinceId{}, ProvinceId(999)}) {
        CHECK_FALSE(owns_army_province(f.world, house, province));
        CHECK_FALSE(owns_army_province(f.world, crown, province));
        CHECK_FALSE(army_province_visible(f.world, house, province));
        CHECK_FALSE(army_province_visible(f.world, crown, province));
        row.province = province;
        row.owner = DynastyId(1);
        CHECK_FALSE(army_visible(f.world, house, row));
        CHECK_FALSE(army_visible(f.world, crown, row));
    }
    World no_economy(Date::from_ymd(1703, 7, 1), 7);
    const auto province = no_economy.create_province(StringId(1), DynastyId{}, pat::core::Fixed32{});
    CHECK_FALSE(owns_army_province(no_economy, crown, province));
}
