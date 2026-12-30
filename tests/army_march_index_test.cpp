#include "pat/sim/army/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

World march_world() {
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t d = 0; d < 2; ++d) {
        REQUIRE(world.create_dynasty(StringId(1 + d)) == DynastyId(d));
    }
    for (std::uint32_t p = 0; p < 4; ++p) {
        REQUIRE(world.create_province(StringId(10 + p), DynastyId(0), Fixed32::from_int(100)) ==
                ProvinceId(p));
    }
    REQUIRE(world.enable_army(ProvinceId(0)));
    return world;
}

void require_indexes(const World& world) {
    pat::test::require_valid(world);
    auto rebuilt = world;
    rebuilt.rebuild_army_indexes();
    CHECK(world.army_index() == rebuilt.army_index());
}

ArmyId add(World& world, OwnerKind kind, std::uint32_t province, DynastyId house = DynastyId(0)) {
    Army row;
    row.owner_kind = kind;
    row.owner = kind == OwnerKind::Dynasty ? house : DynastyId();
    row.tag = kind == OwnerKind::Rebels ? ArmyTag::Insurgents : ArmyTag::Regular;
    row.pos_kind = PosKind::InProvince;
    row.province = row.home = ProvinceId(province);
    row.comp = {1000, 0, 0, 0};
    row.morale_x100 = row.supply_x100 = 10000;
    row.raised_on = world.today();
    const auto id = world.create_army(row);
    REQUIRE(id.has_value());
    require_indexes(world);
    return *id;
}

void march(World& world, ArmyId id, std::uint32_t to) {
    REQUIRE(world.march_army(id, ProvinceId(to), world.today() + 2));
    require_indexes(world);
}

void arrive(World& world, ArmyId id, std::uint32_t province) {
    REQUIRE(world.move_army(id, ProvinceId(province)));
    require_indexes(world);
}

}  // namespace

TEST_CASE("army march indexes: mixed departures and arrivals keep sorted unique membership") {
    auto world = march_world();
    CHECK(world.army_index() == Indexes{});
    const auto crown = add(world, OwnerKind::Crown, 2);
    const auto rebel_a = add(world, OwnerKind::Rebels, 0);
    const auto house = add(world, OwnerKind::Dynasty, 0);
    const auto rebel_b = add(world, OwnerKind::Rebels, 2);
    const auto other_house = add(world, OwnerKind::Dynasty, 1, DynastyId(1));
    const auto untouched_rebel = add(world, OwnerKind::Rebels, 3);
    const auto untouched_crown = add(world, OwnerKind::Crown, 3);
    CHECK(world.army_index().contested ==
          std::vector<ProvinceId>{ProvinceId(0), ProvinceId(2), ProvinceId(3)});

    march(world, rebel_b, 1);
    march(world, house, 1);
    march(world, crown, 1);
    CHECK(world.army_index().moving == std::vector<ArmyId>{crown, house, rebel_b});
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(3)});
    CHECK(world.armies_in(ProvinceId(0)) == std::vector<ArmyId>{rebel_a});
    CHECK(world.armies_in(ProvinceId(2)).empty());

    arrive(world, rebel_b, 1);
    arrive(world, crown, 1);
    arrive(world, house, 1);
    CHECK(world.army_index().moving.empty());
    CHECK(world.armies_in(ProvinceId(1)) == std::vector<ArmyId>{crown, house, rebel_b, other_house});
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(1), ProvinceId(3)});
    // An unchanged placement and unrelated army fields do not duplicate either index.
    arrive(world, house, 1);
    auto changed = *world.find_army(house);
    changed.morale_x100 = 8000;
    REQUIRE(world.update_army(changed));
    require_indexes(world);

    march(world, rebel_b, 0);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(3)});
    arrive(world, rebel_b, 0);
    arrive(world, house, 0);
    arrive(world, crown, 0);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(0), ProvinceId(3)});
    march(world, house, 1);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(0), ProvinceId(3)});
    march(world, crown, 1);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(3)});
    arrive(world, house, 0);
    march(world, rebel_a, 2);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(0), ProvinceId(3)});
    march(world, rebel_b, 2);
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(3)});
    CHECK(world.armies_in(ProvinceId(3)) == std::vector<ArmyId>{untouched_rebel, untouched_crown});
    CHECK(world.armies_in(ProvinceId(1)) == std::vector<ArmyId>{other_house});
    CHECK(world.army_index().moving == std::vector<ArmyId>{crown, rebel_a, rebel_b});
}

TEST_CASE("army march indexes: edge and front updates preserve empty province indexes") {
    auto world = march_world();
    Front front;
    front.front = kNorthFront;
    front.state = FrontState::War;
    front.state_since = world.today();
    REQUIRE(world.set_front(front));
    const auto id = add(world, OwnerKind::Crown, 0);
    march(world, id, 1);
    CHECK(world.army_index().by_province.empty());
    CHECK(world.army_index().contested.empty());
    auto changed = *world.find_army(id);
    changed.province = ProvinceId(3);
    changed.to = ProvinceId(2);
    changed.arrive_on = world.today() + 4;
    REQUIRE(world.update_army(changed));
    require_indexes(world);
    CHECK(world.army_index().moving == std::vector<ArmyId>{id});
    changed.arrive_on = world.today() + 5;
    REQUIRE(world.update_army(changed));
    require_indexes(world);
    CHECK(world.army_index().moving == std::vector<ArmyId>{id});

    changed.pos_kind = PosKind::OnFront;
    changed.front = kNorthFront;
    changed.to = ProvinceId();
    changed.arrive_on = kNoDate;
    REQUIRE(world.update_army(changed));
    require_indexes(world);
    CHECK(world.army_index() == Indexes{});
    changed.province = ProvinceId(1);
    REQUIRE(world.update_army(changed));
    require_indexes(world);
    CHECK(world.army_index() == Indexes{});
    const auto on_front = world.create_army(changed);
    REQUIRE(on_front.has_value());
    require_indexes(world);
    CHECK(world.army_index() == Indexes{});
    REQUIRE(world.remove_army(*on_front));
    require_indexes(world);

    changed.pos_kind = PosKind::OnEdge;
    changed.front = 0;
    changed.to = ProvinceId(2);
    changed.arrive_on = world.today() + 2;
    REQUIRE(world.update_army(changed));
    require_indexes(world);
    CHECK(world.army_index().moving == std::vector<ArmyId>{id});
    const auto on_edge = world.create_army(changed);
    REQUIRE(on_edge.has_value());
    require_indexes(world);
    CHECK(world.army_index().moving == std::vector<ArmyId>{id, *on_edge});
    REQUIRE(world.remove_army(*on_edge));
    require_indexes(world);
    arrive(world, id, 2);
    CHECK(world.army_index().moving.empty());
    CHECK(world.armies_in(ProvinceId(2)) == std::vector<ArmyId>{id});
    CHECK(world.army_index().contested.empty());
}

TEST_CASE("army march indexes: merge and removal retain the full rebuild path") {
    auto world = march_world();
    const auto first = add(world, OwnerKind::Crown, 0);
    const auto second = add(world, OwnerKind::Crown, 0);
    const auto rebel = add(world, OwnerKind::Rebels, 0);
    REQUIRE(world.merge_armies(first, second));
    require_indexes(world);
    CHECK(world.armies_in(ProvinceId(0)) == std::vector<ArmyId>{first, rebel});
    CHECK(world.army_index().contested == std::vector<ProvinceId>{ProvinceId(0)});
    REQUIRE(world.remove_army(rebel));
    require_indexes(world);
    CHECK(world.army_index().contested.empty());
    march(world, first, 1);
    REQUIRE(world.remove_army(first));
    require_indexes(world);
    CHECK(world.army_index() == Indexes{});
    const auto next = add(world, OwnerKind::Rebels, 2);
    REQUIRE(world.remove_army(next));
    require_indexes(world);
    CHECK(world.army_index() == Indexes{});
}
