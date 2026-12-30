#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;

namespace {
Army rebel(const MovementFixture& scene, std::uint32_t province = 0) {
    auto unit = *scene.world.find_army(scene.id);
    unit.owner_kind = OwnerKind::Rebels;
    unit.owner = {};
    unit.tag = ArmyTag::Insurgents;
    unit.province = ProvinceId(province);
    return unit;
}
void unrest(MovementFixture& scene, std::uint32_t province, std::int32_t points) {
    scene.world.economy_columns_mut().unrest[province] = pat::core::Fixed32::from_int(points);
}
}  // namespace

TEST_CASE("rebel destination: live threshold and highest unrest then lowest world id") {
    MovementFixture scene;
    const auto& routes = *scene.config.army_routes;
    auto rules = *scene.config.army_rules;
    const auto unit = rebel(scene, 1);
    unrest(scene, 0, 59);
    unrest(scene, 2, 60);
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(2));
    unrest(scene, 0, 60);
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(0));
    unrest(scene, 2, 61);
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(2));
    rules.rebels_spread_unrest = 62;
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, unit).valid());
}

TEST_CASE("rebel destination: range stays centered on home after movement and uses supplied rules") {
    MovementFixture scene;
    const auto& routes = *scene.config.army_routes;
    auto rules = *scene.config.army_rules;
    const auto unit = rebel(scene, 2);
    unrest(scene, 1, 60);
    unrest(scene, 3, 100);
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(1));
    rules.rebels_range_edges = 3;
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(3));
}

TEST_CASE("rebel destination: isolated army and invalid or nonstationed armies have no candidate") {
    MovementFixture scene;
    const auto& routes = *scene.config.army_routes;
    const auto& rules = *scene.config.army_rules;
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, rebel(scene, 4)).valid());
    unrest(scene, 1, 100);
    auto unit = rebel(scene);
    CHECK(routes.rebel_destination(scene.world, rules, unit) == ProvinceId(1));
    unit.pos_kind = PosKind::OnEdge;
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, unit).valid());
    unit = rebel(scene);
    unit.home = {};
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, unit).valid());
    unit = rebel(scene);
    unit.province = {};
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, unit).valid());
    CHECK_FALSE(routes.rebel_destination(scene.world, rules, *scene.world.find_army(scene.id)).valid());
    World empty(Date::from_ymd(1703, 1, 1), 7);
    CHECK_FALSE(routes.rebel_destination(empty, rules, rebel(scene)).valid());
}
