#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/supply.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <utility>
#include <vector>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;

namespace {
void food(World& world, ProvinceId province, std::uint32_t townsfolk) {
    (void)world.set_group_size(province, economy::Group::Peasants, 0);
    (void)world.set_group_size(province, economy::Group::Townsfolk, townsfolk);
    (void)world.set_group_size(province, economy::Group::Cossacks, 0);
}
}  // namespace

TEST_SUITE("army retreat") {
    TEST_CASE("origin takes priority, then arrival supply, then province id") {
        MovementFixture s;
        REQUIRE(s.world.move_army(s.id, ProvinceId(1)));
        const auto& routes = *s.config.army_routes;
        const auto& rules = *s.config.army_rules;
        const auto unit = *s.world.find_army(s.id);
        food(s.world, ProvinceId(0), 1000);
        food(s.world, ProvinceId(2), 5000);
        const auto before = s.world.compute_hash();
        CHECK(routes.retreat_to(s.world, rules, unit) == ProvinceId(2));
        CHECK(routes.retreat_to(s.world, rules, unit, ProvinceId(0)) == ProvinceId(0));
        CHECK(routes.retreat_to(s.world, rules, unit, ProvinceId(3)) == ProvinceId(2));
        CHECK(s.world.compute_hash() == before);
        food(s.world, ProvinceId(0), 5000);
        CHECK(routes.retreat_to(s.world, rules, unit) == ProvinceId(0));
        s.world.set_province_owner(ProvinceId(0), DynastyId(1));
        CHECK(routes.retreat_to(s.world, rules, unit, ProvinceId(0)) == ProvinceId(2));
        s.world.set_province_owner(ProvinceId(2), DynastyId(1));
        CHECK_FALSE(routes.retreat_to(s.world, rules, unit).valid());
    }

    TEST_CASE("hostile occupants block origins and destinations while friendly armies do not") {
        MovementFixture s;
        REQUIRE(s.world.move_army(s.id, ProvinceId(1)));
        const auto& routes = *s.config.army_routes;
        const auto& rules = *s.config.army_rules;
        const auto unit = *s.world.find_army(s.id);
        Army other = unit;
        other.province = other.home = ProvinceId(0);
        const auto friendly = s.world.create_army(other);
        REQUIRE(friendly);
        CHECK(routes.retreat_to(s.world, rules, unit, ProvinceId(0)) == ProvinceId(0));
        other.owner_kind = OwnerKind::Rebels;
        other.owner = {};
        other.tag = ArmyTag::Insurgents;
        const auto enemy = s.world.create_army(other);
        REQUIRE(enemy);
        CHECK(routes.retreat_to(s.world, rules, unit, ProvinceId(0)) == ProvinceId(2));
        REQUIRE(s.world.move_army(*enemy, ProvinceId(2)));
        CHECK(routes.retreat_to(s.world, rules, unit) == ProvinceId(0));
        other.province = other.home = ProvinceId(0);
        REQUIRE(s.world.create_army(other));
        CHECK_FALSE(routes.retreat_to(s.world, rules, unit).valid());
    }

    TEST_CASE("arrival supply includes the retreating army in the current shared pool") {
        MovementFixture s;
        REQUIRE(s.world.move_army(s.id, ProvinceId(1)));
        const auto& routes = *s.config.army_routes;
        const auto& rules = *s.config.army_rules;
        const auto unit = *s.world.find_army(s.id);
        food(s.world, ProvinceId(0), 5000);
        food(s.world, ProvinceId(2), 6000);
        REQUIRE(s.world.set_province_owner_kind(ProvinceId(2), economy::OwnerKind::Church));
        const auto zero = supply_forecast(s.world, rules, routes, s.id, ProvinceId(0));
        const auto two = supply_forecast(s.world, rules, routes, s.id, ProvinceId(2));
        REQUIRE(zero);
        REQUIRE(two);
        REQUIRE(zero->pool.limit > two->pool.limit);
        CHECK(routes.retreat_to(s.world, rules, unit) == ProvinceId(0));
        // A foreign house changes the shared access factor despite being non-hostile.
        Army guest = unit;
        guest.owner = DynastyId(1);
        guest.province = guest.home = ProvinceId(0);
        guest.comp = {20000, 0, 0, 0};
        REQUIRE(s.world.create_army(guest));
        const auto after = supply_forecast(s.world, rules, routes, s.id, ProvinceId(0));
        REQUIRE(after);
        REQUIRE(after->pool.limit < two->pool.limit);
        CHECK(routes.retreat_to(s.world, rules, unit) == ProvinceId(2));
    }

    TEST_CASE("province tie breaking uses world ids even when graph nodes are reordered") {
        MovementFixture s;
        REQUIRE(s.world.move_army(s.id, ProvinceId(1)));
        std::vector<GraphNode> nodes;
        for (const auto p : {4U, 2U, 0U, 3U, 1U}) {
            nodes.push_back({s.world.provinces().name[p], 0, 0});
        }
        auto built =
            ProvinceGraph::build(std::move(nodes), {{4, 1, 120, Road::None}, {4, 2, 120, Road::None}});
        REQUIRE(built);
        const auto graph = std::make_shared<const ProvinceGraph>(std::move(built).value());
        const std::vector<Terrain> terrain(5, Terrain::Plain);
        const auto routes = Routes::build(s.world, graph, terrain, *s.config.army_rules);
        REQUIRE(routes);
        food(s.world, ProvinceId(0), 5000);
        food(s.world, ProvinceId(2), 5000);
        CHECK(routes.value().retreat_to(s.world, *s.config.army_rules, *s.world.find_army(s.id)) ==
              ProvinceId(0));
        auto detached = *s.world.find_army(s.id);
        detached.province = ProvinceId(4);
        CHECK_FALSE(routes.value().retreat_to(s.world, *s.config.army_rules, detached).valid());
        detached.province = {};
        CHECK_FALSE(routes.value().retreat_to(s.world, *s.config.army_rules, detached).valid());
    }

    TEST_CASE("worlds without economy use equal supply and rebels retain their passage range") {
        MovementFixture s;
        World world(s.world.today(), 7);
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == DynastyId(0));
        for (std::uint32_t p = 0; p < 5; ++p) {
            REQUIRE(world.create_province(s.world.provinces().name[p],
                                          DynastyId(0),
                                          pat::core::Fixed32::from_int(100)) == ProvinceId(p));
        }
        REQUIRE(world.enable_army(ProvinceId(0)));
        auto unit = *s.world.find_army(s.id);
        unit.province = ProvinceId(1);
        const auto id = world.create_army(unit);
        REQUIRE(id);
        CHECK(s.config.army_routes->retreat_to(world, *s.config.army_rules, *world.find_army(*id)) ==
              ProvinceId(0));
        unit.owner_kind = OwnerKind::Rebels;
        unit.owner = {};
        unit.tag = ArmyTag::Insurgents;
        unit.home = ProvinceId(4);  // Isolated from every candidate in the short map.
        CHECK_FALSE(s.config.army_routes->retreat_to(world, *s.config.army_rules, unit).valid());
    }
}
