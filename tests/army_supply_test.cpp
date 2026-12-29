#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <vector>

#include "army_route_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;
constexpr ProvinceId kHome(0);

struct SupplyScene : MovementFixture {
    SupplyScene() {
        auto rules = std::make_shared<ArmyRules>(*config.army_rules);
        rules->seasons[6].supply_pm = 1000;
        config.army_rules = std::move(rules);
        world.set_province_owner(kHome, DynastyId(0));
        set_grain(20'000);
    }
    void set_grain(std::uint32_t townsfolk) {
        (void)world.set_group_size(kHome, economy::Group::Peasants, 0);
        (void)world.set_group_size(kHome, economy::Group::Townsfolk, townsfolk);
        (void)world.set_group_size(kHome, economy::Group::Cossacks, 0);
    }
    SupplyPool preview() const {
        return province_supply(world, *config.army_rules, *config.army_routes, kHome);
    }
    std::size_t queue(std::vector<Command>& commands) const {
        return queue_supply(world, *config.army_rules, *config.army_routes, commands);
    }
};

TEST_CASE("army supply: scarce population applies mixed-branch hunger at the next command boundary") {
    MovementFixture scene;
    // Economy initialization populated the province with 100,000 peasants. Set every
    // productive group explicitly, as in the 100 occupied-district benchmark.
    (void)scene.world.set_group_size(kHome, economy::Group::Peasants, 0);
    (void)scene.world.set_group_size(kHome, economy::Group::Townsfolk, 2000);
    (void)scene.world.set_group_size(kHome, economy::Group::Cossacks, 0);
    auto row = *scene.world.find_army(scene.id);
    row.comp = {2000, 700, 300, 0};
    row.supply_x100 = 5000;
    REQUIRE(scene.world.update_army(row));
    const auto forecast =
        supply_forecast(scene.world, *scene.config.army_rules, *scene.config.army_routes, scene.id, kHome);
    REQUIRE(forecast);
    CHECK(forecast->pool.limit == 880);
    CHECK(forecast->pool.need == 3350);
    CHECK(forecast->pool.shortage_pm == 738);
    CHECK(forecast->next.supply_x100 == 4558);
    CHECK(forecast->next.morale_x100 == 7779);
    CHECK(forecast->next.losses == (Composition{11, 4, 2, 0}));
    Simulation live(scene.world, scene.config);
    install_army_supply_system(live);
    CHECK(live.tick().internal_commands.applied == 0);
    REQUIRE(live.world().find_army(scene.id));
    CHECK(*live.world().find_army(scene.id) == row);
    REQUIRE(live.pending_internal().size() == 1);
    const auto& batch = std::get<cmd::ApplyArmyAttrition>(live.pending_internal()[0].payload);
    CHECK(batch.province == kHome);
    REQUIRE(batch.entries.size() == 1);
    CHECK(batch.entries[0].army == scene.id);
    CHECK(batch.entries[0].loss == forecast->next.losses);
    CHECK(batch.entries[0].supply_x100 == forecast->next.supply_x100);
    CHECK(batch.entries[0].morale_delta == forecast->next.morale_x100 - row.morale_x100);
    const auto& day = live.tick();
    CHECK(day.internal_commands.applied == 1);
    CHECK(day.internal_commands.rejected == 0);
    REQUIRE(live.world().find_army(scene.id));
    const auto& after = *live.world().find_army(scene.id);
    CHECK(after.comp == (Composition{1989, 696, 298, 0}));
    CHECK(after.supply_x100 == forecast->next.supply_x100);
    CHECK(after.morale_x100 == forecast->next.morale_x100);
    CHECK(live.pending_internal().size() == 1);
}

TEST_CASE("army supply: a common access factor is weighted by demand and independent of id order") {
    for (const bool guest_first : {false, true}) {
        SupplyScene scene;
        auto local = *scene.world.find_army(scene.id);
        auto guest = local;
        guest.owner = DynastyId(1);
        guest.comp = {0, 4'000, 0, 0};
        REQUIRE(scene.world.remove_army(scene.id));
        REQUIRE(scene.world.create_army(guest_first ? guest : local));
        REQUIRE(scene.world.create_army(guest_first ? local : guest));
        const auto pool = scene.preview();
        // 2,000 at 1000 per mille, 6,000 at 400 per mille. The province has one 550 per mille pool.
        CHECK(pool.limit == 4400);
        CHECK(pool.need == 8000);
        CHECK(pool.cover_pm == 550);
        std::vector<Command> orders;
        CHECK(scene.queue(orders) == 1);
        REQUIRE(orders.size() == 1);
        const auto& batch = std::get<cmd::ApplyArmyAttrition>(orders.front().payload);
        REQUIRE(batch.entries.size() == 2);
        CHECK(batch.entries[0].supply_x100 == 8730);
        CHECK(batch.entries[1].supply_x100 == 8730);
        CHECK(batch.entries[0].army < batch.entries[1].army);
        REQUIRE(scene.world.set_province_owner_kind(kHome, economy::OwnerKind::Crown));
        CHECK(scene.preview().limit == 8000);
    }
}

TEST_CASE(
    "army supply: preview adds a visitor with destination access just once and predicts the next orders") {
    SupplyScene scene;
    const auto& rules = *scene.config.army_rules;
    const auto& routes = *scene.config.army_routes;
    auto visitor = *scene.world.find_army(scene.id);
    visitor.province = visitor.home = ProvinceId(1);
    visitor.comp = {0, 4'000, 0, 0};
    visitor.owner = DynastyId(1);
    visitor.supply_x100 = 5100;
    scene.world.set_province_owner(visitor.home, visitor.owner);
    const auto visiting = scene.world.create_army(visitor);
    REQUIRE(visiting);
    const auto before = scene.world.compute_hash();
    economy::Breakdown limit, attrition;
    const auto forecast = supply_forecast(scene.world, rules, routes, *visiting, kHome, &limit, &attrition);
    REQUIRE(forecast);
    CHECK(forecast->pool.limit == 4400);
    CHECK(forecast->pool.need == 8000);
    CHECK(forecast->next.days_to_attrition == 1);
    CHECK(forecast->next.supply_x100 == 4830);
    CHECK(army_size(forecast->next.losses) > 0);
    CHECK(limit.total() == forecast->pool.limit);
    CHECK(limit.is_consistent());
    CHECK(attrition.total() == forecast->pool.attrition_ppm);
    CHECK(attrition.is_consistent());
    CHECK_FALSE(supply_forecast(scene.world, rules, routes, *visiting, ProvinceId{}));
    CHECK_FALSE(supply_forecast(scene.world, rules, routes, *visiting + 1, kHome));
    CHECK(scene.world.compute_hash() == before);
    REQUIRE(scene.world.move_army(*visiting, kHome));
    const auto arrived = supply_forecast(scene.world, rules, routes, *visiting, kHome);
    REQUIRE(arrived);
    CHECK(arrived->pool == forecast->pool);
    CHECK(arrived->pool == scene.preview());
    CHECK(arrived->next == forecast->next);
    std::vector<Command> orders;
    CHECK(scene.queue(orders) == 1);
    REQUIRE(orders.size() == 1);
    const auto& rows = std::get<cmd::ApplyArmyAttrition>(orders.front().payload).entries;
    REQUIRE(rows.size() == 2);
    CHECK(rows.back().army == *visiting);
    CHECK(rows.back().supply_x100 == forecast->next.supply_x100);
    CHECK(rows.back().morale_delta == forecast->next.morale_x100 - visitor.morale_x100);
    CHECK(rows.back().loss == forecast->next.losses);
}

TEST_CASE("army supply: a wire split never splits the pool and a pending day survives a save") {
    SupplyScene scene;
    REQUIRE(scene.world.set_province_owner_kind(kHome, economy::OwnerKind::Crown));
    auto row = *scene.world.find_army(scene.id);
    row.supply_x100 = 5100;
    REQUIRE(scene.world.update_army(row));
    row.owner_kind = OwnerKind::Crown;
    row.owner = {};
    for (int i = 0; i < 9; ++i)
        REQUIRE(scene.world.create_army(row));
    REQUIRE(
        check_army_invariants(scene.world, *scene.config.army_rules, scene.config.army_routes.get()).empty());
    const auto pool = scene.preview();
    REQUIRE(pool.shortage_pm == 600);
    Simulation live(scene.world, scene.config);
    install_army_supply_system(live);
    (void)live.tick();
    const auto pending = live.pending_internal();
    REQUIRE(pending.size() == 2);
    CHECK(std::get<cmd::ApplyArmyAttrition>(pending[0].payload).entries.size() == 8);
    CHECK(std::get<cmd::ApplyArmyAttrition>(pending[1].payload).entries.size() == 2);
    auto saved =
        deserialize_save(serialize_save(live.world(), pending), nullptr, scene.config.army_routes.get());
    REQUIRE(saved);
    Simulation loaded(scene.world, scene.config);
    install_army_supply_system(loaded);
    loaded.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    const auto& day = live.tick();
    CHECK(day.internal_commands.applied == 2);
    CHECK(day.internal_commands.rejected == 0);
    (void)loaded.tick();
    REQUIRE(live.world().army().armies.size() == 10);
    for (const auto& unit : live.world().army().armies) {
        CHECK(unit.supply_x100 == 4740);
        CHECK(unit.morale_x100 == 7820);
        CHECK(unit.size() == 1991);
    }
    CHECK(live.world().compute_hash() == loaded.world().compute_hash());
    CHECK(std::ranges::equal(live.pending_internal(), loaded.pending_internal()));
    CHECK(live.command_log() == loaded.command_log());
}

TEST_CASE("army supply: empty districts and moving armies are skipped and full stock emits nothing") {
    SupplyScene scene;
    auto row = *scene.world.find_army(scene.id);
    row.supply_x100 = kMaxMoraleX100;
    REQUIRE(scene.world.update_army(row));
    std::vector<Command> orders;
    CHECK(scene.world.provinces().size() == 5);
    CHECK(scene.queue(orders) == 1);
    CHECK(orders.empty());
    const auto tomorrow = scene.world.today() + 1;
    REQUIRE(scene.world.march_army(scene.id, ProvinceId(1), tomorrow));
    CHECK(scene.queue(orders) == 0);
    CHECK(orders.empty());
    auto second = row;
    // The full original needed no order. Each stationary detachment now needs replenishment.
    second.supply_x100 = kMaxMoraleX100 / 2;
    second.province = ProvinceId(2);
    REQUIRE(scene.world.create_army(second));
    second.province = ProvinceId(4);
    REQUIRE(scene.world.create_army(second));
    CHECK(scene.queue(orders) == 2);
    REQUIRE(orders.size() == 2);
    CHECK(std::get<cmd::ApplyArmyAttrition>(orders[0].payload).province == ProvinceId(2));
    CHECK(std::get<cmd::ApplyArmyAttrition>(orders[1].payload).province == ProvinceId(4));
}

TEST_CASE("army supply: a bad later entry rejects the whole batch before the first loss") {
    SupplyScene scene;
    const auto second = scene.world.create_army(*scene.world.find_army(scene.id));
    REQUIRE(second);
    std::vector<Command> orders;
    REQUIRE(scene.queue(orders) == 1);
    REQUIRE(orders.size() == 1);
    auto& batch = std::get<cmd::ApplyArmyAttrition>(orders[0].payload);
    REQUIRE(batch.entries.size() == 2);
    SUBCASE("duplicate") {
        batch.entries[1].army = scene.id;
    }
    SUBCASE("different province") {
        batch.province = ProvinceId(1);
    }
    SUBCASE("overdraft") {
        batch.entries[1].loss[0] = 2001;
    }
    SUBCASE("forged flags") {
        batch.entries[1].flags_set = kArmyUnreliable;
    }
    SUBCASE("reserved source") {
        batch.reason = cmd::AttritionReason::Coup;
    }
    SUBCASE("story cannot combine supply and morale or clear arrears") {
        batch.reason = cmd::AttritionReason::Event;
        batch.entries[1].supply_x100 = 100;
        batch.entries[1].morale_delta = 100;
    }
    SUBCASE("story cannot invent a payroll record") {
        batch.reason = cmd::AttritionReason::Event;
        batch.entries[1].arrears = 1;
    }
    SUBCASE("morale below zero") {
        batch.entries[1].morale_delta = -8001;
    }
    SUBCASE("empty") {
        batch.entries.clear();
    }
    const auto before = scene.world.compute_hash();
    CommandLog log;
    const auto stats = process_commands(scene.world, orders, CommandSource::Internal, log, scene.content());
    CHECK(stats.applied == 0);
    CHECK(stats.rejected == 1);
    CHECK(scene.world.compute_hash() == before);
}

TEST_CASE("army supply: falling below the minimum dissolves an army without returning losses as recruits") {
    SupplyScene scene;
    scene.set_grain(0);
    auto row = *scene.world.find_army(scene.id);
    row.comp = {500, 0, 0, 0};
    row.supply_x100 = 0;
    REQUIRE(scene.world.update_army(row));
    const auto reserve = scene.world.manpower(row.side());
    Simulation live(scene.world, scene.config);
    install_army_supply_system(live);
    live.run_days(2);
    CHECK_FALSE(live.world().find_army(scene.id));
    CHECK(live.world().army_index().by_province.empty());
    CHECK(live.world().manpower(row.side()) == reserve);
    CHECK(live.pending_internal().empty());
}
}  // namespace
