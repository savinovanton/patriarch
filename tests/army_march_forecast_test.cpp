#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/march_forecast.hpp"

#include <doctest/doctest.h>

#include <array>
#include <utility>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {
using pat::test::army::MovementFixture;

void matches_movement(MovementFixture& fixture, std::uint32_t target) {
    const auto departure = fixture.world.today() + 1;
    const auto initial = *fixture.world.find_army(fixture.id);
    const auto before = fixture.world.compute_hash();
    const auto forecast = march_forecast(fixture.world,
                                         *fixture.config.army_rules,
                                         *fixture.config.army_routes,
                                         initial,
                                         ProvinceId(target),
                                         departure);
    REQUIRE(forecast);
    CHECK(fixture.world.compute_hash() == before);

    Simulation simulation(fixture.world, fixture.config);
    install_army_muster_system(simulation);
    install_army_movement_system(simulation);
    REQUIRE(simulation.submit(fixture.move(target)));
    simulation.tick();
    REQUIRE(simulation.world().today() == departure);
    REQUIRE(simulation.world().find_army(fixture.id)->pos_kind == PosKind::OnEdge);
    for (std::int32_t day = 0; day < forecast->days; ++day) {
        REQUIRE(simulation.world().find_army(fixture.id)->pos_kind == PosKind::OnEdge);
        simulation.tick();
    }
    const auto* arrived = simulation.world().find_army(fixture.id);
    REQUIRE(arrived);
    CHECK(simulation.world().today() == departure + forecast->days);
    CHECK(arrived->pos_kind == PosKind::InProvince);
    CHECK(arrived->province == ProvinceId(target));
    CHECK(arrived->supply_x100 == forecast->supply_x100);
    CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);
}
}  // namespace

TEST_SUITE("army march forecast") {
    TEST_CASE("forecast agrees with live movement over one and multiple seasonal edges") {
        for (const auto& [date, target] : std::array{std::pair{Date::from_ymd(1703, 7, 1), 1U},
                                                     std::pair{Date::from_ymd(1703, 4, 1), 1U},
                                                     std::pair{Date::from_ymd(1703, 7, 1), 3U},
                                                     std::pair{Date::from_ymd(1703, 3, 28), 3U}}) {
            MovementFixture fixture(date);
            matches_movement(fixture, target);
        }
    }

    TEST_CASE("long routes renew their live route page") {
        MovementFixture fixture(Date::from_ymd(1703, 7, 1), MovementFixture::Map::Long);
        matches_movement(fixture, 30);
    }

    TEST_CASE("hypothetical units and no movement preserve initial supply") {
        MovementFixture fixture;
        auto unit = *fixture.world.find_army(fixture.id);
        unit.id = 999;
        const auto before = fixture.world.compute_hash();
        const auto forecast = march_forecast(fixture.world,
                                             *fixture.config.army_rules,
                                             *fixture.config.army_routes,
                                             unit,
                                             unit.province,
                                             fixture.world.today());
        REQUIRE(forecast);
        CHECK(forecast->days == 0);
        CHECK(forecast->supply_x100 == unit.supply_x100);
        CHECK(fixture.world.compute_hash() == before);
    }

    TEST_CASE("unreachable unauthorized invalid and overflowing forecasts fail") {
        MovementFixture fixture;
        auto unit = *fixture.world.find_army(fixture.id);
        const auto forecast = [&](ProvinceId target, Date departure) {
            return march_forecast(fixture.world,
                                  *fixture.config.army_rules,
                                  *fixture.config.army_routes,
                                  unit,
                                  target,
                                  departure);
        };
        CHECK_FALSE(forecast(ProvinceId(4), fixture.world.today()));
        CHECK_FALSE(forecast(ProvinceId(99), fixture.world.today()));
        CHECK_FALSE(forecast(ProvinceId(1), kNoDate));
        CHECK_FALSE(forecast(ProvinceId(1), Date::from_days(kSaneDateLimit - 1)));
        fixture.world.set_province_owner(ProvinceId(1), DynastyId(1));
        CHECK_FALSE(forecast(ProvinceId(3), fixture.world.today()));
        fixture.world.set_province_owner(ProvinceId(1), DynastyId(0));
        unit.pos_kind = PosKind::OnEdge;
        CHECK_FALSE(forecast(ProvinceId(1), fixture.world.today()));
    }

    TEST_CASE("march supply saturates at zero") {
        MovementFixture fixture;
        auto unit = *fixture.world.find_army(fixture.id);
        unit.supply_x100 = 1;
        REQUIRE(fixture.world.update_army(unit));
        matches_movement(fixture, 3);
    }
}
