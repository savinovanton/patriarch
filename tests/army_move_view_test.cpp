#include "pat/game/army_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/march_time.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/text.hpp"

#include <doctest/doctest.h>

#include <array>

#include "army_battle_fixture.hpp"
#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using test::army::MovementFixture;

TEST_CASE("Army supply and march views share allocation but use projected end stock for the next day") {
    MovementFixture f;
    REQUIRE(f.world.set_group_size(ProvinceId(2), economy::Group::Townsfolk, 1000) == 1000);
    economy::Breakdown capacity, attrition;
    const auto expected = supply_forecast(
        f.world, *f.config.army_rules, *f.config.army_routes, f.id, ProvinceId(2), &capacity, &attrition);
    REQUIRE(expected);
    const auto supply = pat::game::build_army_supply_view(test::army::view_context(f), f.id, ProvinceId(2));
    REQUIRE(supply);
    CHECK(supply->limit == expected->pool.limit);
    CHECK(supply->need == expected->pool.need);
    CHECK(supply->shortage_pm == expected->pool.shortage_pm);
    CHECK(supply->tomorrow_x100 == expected->next.supply_x100);
    CHECK(supply->days_to_losses == expected->next.days_to_attrition);
    CHECK(supply->capacity == pat::game::army_explanation(test::army::view_context(f), capacity));
    CHECK(supply->attrition == pat::game::army_explanation(test::army::view_context(f), attrition));
    const auto move = pat::game::build_army_move_view(test::army::view_context(f), f.id, ProvinceId(2));
    REQUIRE(move);
    REQUIRE(move->supply);
    auto arrival = *f.world.find_army(f.id);
    arrival.supply_x100 = move->end_supply_x100;
    const auto next = supply_step(*f.config.army_rules, expected->pool, arrival);
    CHECK(move->supply->limit == supply->limit);
    CHECK(move->supply->need == supply->need);
    CHECK(move->supply->tomorrow_x100 == next.supply_x100);
    CHECK(move->supply->days_to_losses == next.days_to_attrition);
    CHECK(move->supply->tomorrow_x100 < supply->tomorrow_x100);
}

TEST_CASE("Army move view estimates only the first visible rebel with arrival stock") {
    MovementFixture f;
    const auto first = test::army::add_rebels(f, ProvinceId(1), 3000);
    (void)test::army::add_rebels(f, ProvinceId(1), 200);
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto view = pat::game::build_army_move_view(test::army::view_context(f), f.id, ProvinceId(1));
    REQUIRE(view);
    REQUIRE(view->days);
    auto incoming = *f.world.find_army(f.id);
    incoming.supply_x100 = view->end_supply_x100;
    BattleContext battle;
    battle.terrain = f.config.army_routes->terrain(ProvinceId(1));
    economy::Breakdown probability;
    const auto estimate = estimate_battle(
        *f.config.army_rules, incoming, *f.world.find_army(first), battle, nullptr, nullptr, &probability);
    CHECK(view->victory_pm == estimate.p_win_pm);
    CHECK(view->probability == pat::game::army_explanation(test::army::view_context(f), probability));
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
}

TEST_CASE("Army forecasts omit hidden destination groups and all foreign private projections") {
    MovementFixture f;
    for (std::uint32_t p = 1; p < 5; ++p) {
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
        REQUIRE(f.world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown));
    }
    const auto hidden = test::army::add_rebels(f, ProvinceId(3), 1000);
    const auto before = pat::game::build_army_move_view(test::army::view_context(f), f.id, ProvinceId(3));
    REQUIRE(before);
    REQUIRE(before->days);
    CHECK_FALSE(before->supply);
    CHECK_FALSE(before->victory_pm);
    CHECK(before->probability.label.empty());
    CHECK_FALSE(pat::game::build_army_supply_view(test::army::view_context(f), f.id, ProvinceId(3)));
    auto changed = *f.world.find_army(hidden);
    changed.comp = {30000, 0, 0, 0};
    REQUIRE(f.world.update_army(changed));
    REQUIRE(f.world.set_group_size(ProvinceId(3), economy::Group::Townsfolk, 20000) == 20000);
    const auto after = pat::game::build_army_move_view(test::army::view_context(f), f.id, ProvinceId(3));
    REQUIRE(after);
    CHECK(after->days == before->days);
    CHECK(after->arrival == before->arrival);
    CHECK(after->end_supply_x100 == before->end_supply_x100);
    CHECK(after->first_leg == before->first_leg);
    CHECK_FALSE(after->supply);
    CHECK_FALSE(after->victory_pm);
    CHECK_FALSE(pat::game::build_army_move_view(test::army::view_context(f), hidden, ProvinceId(2)));
    CHECK_FALSE(pat::game::build_army_supply_view(test::army::view_context(f), hidden, ProvinceId(2)));
}

TEST_CASE("Army move view keeps shared denials and rejects unavailable forces") {
    MovementFixture f;
    auto no_routes = test::army::view_context(f);
    no_routes.rules.army_routes = nullptr;
    const auto view = pat::game::build_army_move_view(no_routes, f.id, ProvinceId(1));
    REQUIRE(view);
    CHECK_FALSE(view->days);
    CHECK(view->denial ==
          pat::game::army_denial(
              no_routes,
              check_move(f.world, *f.config.army_rules, nullptr, DynastyId(0), {f.id, ProvinceId(1), 0})));
    CHECK_FALSE(pat::game::build_army_supply_view(no_routes, f.id, ProvinceId(1)));
    CHECK_FALSE(pat::game::build_army_move_view(test::army::view_context(f), 999, ProvinceId(1)));
    auto invalid = test::army::view_context(f);
    invalid.viewer = {};
    CHECK_FALSE(pat::game::build_army_move_view(invalid, f.id, ProvinceId(1)));
}

TEST_CASE("Army marching reroute previews match opening steps, committed edges and endpoint cancellation") {
    struct Case {
        bool arrival_boundary;
        std::uint32_t original;
        std::uint32_t replacement;
    };
    const std::array<Case, 4> cases{{{false, 3, 2}, {false, 3, 1}, {true, 3, 1}, {true, 1, 1}}};
    for (const auto scenario : cases) {
        CAPTURE(scenario.arrival_boundary);
        CAPTURE(scenario.original);
        CAPTURE(scenario.replacement);
        // The committed April edge arrives in May; its date survives the season change.
        MovementFixture f(Date::from_ymd(1703, 4, 29));
        Simulation simulation(f.world, f.config);
        install_army_muster_system(simulation);
        install_army_movement_system(simulation);
        REQUIRE(simulation.submit(f.move(scenario.original)));
        simulation.tick();
        const auto original_arrival = simulation.world().find_army(f.id)->arrive_on;
        if (scenario.arrival_boundary) {
            while (simulation.world().today() < original_arrival - 1)
                simulation.tick();
        }
        const auto& world = simulation.world();
        const auto hash = world.compute_hash();
        const auto rng = world.rng().save();
        pat::game::ArmyContext ctx{test::ui_localizer(), world, DynastyId(0), f.content()};
        const ProvinceId target(scenario.replacement);
        const auto departure = world.today() + 1;
        const auto forecast = march_forecast(
            world, *f.config.army_rules, *f.config.army_routes, *world.find_army(f.id), target, departure);
        REQUIRE(forecast);
        REQUIRE(forecast->committed_days);
        const auto view = pat::game::build_army_move_view(ctx, f.id, target);
        REQUIRE(view);
        REQUIRE(view->days);
        CHECK(view->days == forecast->days);
        CHECK(view->end_supply_x100 == forecast->supply_x100);
        CHECK(view->first_leg_days == *forecast->committed_days);
        CHECK(view->first_leg.note == test::ui_localizer().format("ui.army.move.committed"));
        const std::array targets{target};
        const auto panel = pat::game::build_army_view(ctx, f.id, {targets, {}, 4});
        REQUIRE(panel);
        REQUIRE_FALSE(panel->panel.previews.empty());
        const auto& order = panel->panel.previews.front();
        CHECK(order.kind == ui::ArmyOrderKind::Move);
        CHECK(order.denial.empty());
        CHECK(order.explanation ==
              (*view->days == 0 ? ctx.loc.format("ui.army.order.stop_here")
                                : ctx.loc.format("ui.army.order.reroute", {loc::Arg("days", *view->days)})));
        CHECK(view->speed.empty());
        if (scenario.arrival_boundary && scenario.original == 3) {
            // The old route has committed 1 -> 2 before the replacement can return to 1.
            CHECK(*view->days > *forecast->committed_days);
            CHECK(*forecast->committed_days > 0);
        } else if (scenario.arrival_boundary) {
            CHECK(*view->days == 0);
            CHECK(*forecast->committed_days == 0);
        }
        CHECK(world.compute_hash() == hash);
        CHECK(world.rng().save() == rng);
        const auto expected_arrival = departure + *view->days;
        CHECK(view->arrival == pat::game::format_date(test::ui_localizer(), expected_arrival));
        REQUIRE(simulation.submit(f.move(scenario.replacement)));
        CHECK(simulation.tick().external_commands.rejected == 0);
        while (simulation.world().today() < expected_arrival)
            simulation.tick();
        const auto* arrived = simulation.world().find_army(f.id);
        REQUIRE(arrived);
        CHECK(arrived->pos_kind == PosKind::InProvince);
        CHECK(arrived->province == target);
        CHECK(arrived->supply_x100 == view->end_supply_x100);
        CHECK(simulation.world().find_army_orders(f.id) == nullptr);
    }
}
}  // namespace
