#include "pat/game/court_favor_view.hpp"
#include "pat/game/court_gift.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <limits>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
constexpr sim::DynastyId kHouse{1};
struct GiftScene {
    sim::World world{sim::Date::from_ymd(1703, 5, 20), 398};
    sim::CourtRules rules = sim::CourtRules::defaults();
    GiftScene() {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < 2; ++i) {
            const auto house = world.create_dynasty(core::StringId(i));
            sim::CharacterInit init;
            init.dynasty = house;
            init.birth_date = sim::Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(init);
            REQUIRE(world.set_dynasty_head(house, head));
        }
        test::start_game(world, kHouse);
        REQUIRE(world.enable_economy(sim::DynastyId(0)));
        REQUIRE(world.set_initial_treasury(sim::economy::AccountRef::of(kHouse), 124'837));
    }
    game::CourtContext context() const {
        return {test::ui_localizer(), world, kHouse, {.court = &rules}, {}};
    }
};
}  // namespace

TEST_CASE("Court gifts reuse favor validation and preserve exact kopecks") {
    GiftScene scene;
    const auto snapshot = game::court_gift_snapshot(scene.context(), 99);
    REQUIRE(snapshot.steps.size() == 4);
    CHECK(snapshot.selected == 3);
    for (const auto& step : snapshot.steps) {
        const auto favor = game::build_favor_view(scene.context(), step.rubles * 100);
        CHECK(step.affordable == favor.can_gift);
        CHECK(step.favor_x100 == favor.gift_change_x100);
        CHECK(step.treasury_kop == favor.treasury_kop);
        CHECK(step.treasury_after_kop == favor.remaining_kop);
        CHECK(game::court_gift_order(scene.context(), step.rubles).has_value() == favor.can_gift);
        if (!step.affordable)
            CHECK(step.denial == favor.gift_refusal);
    }
    CHECK(snapshot.steps[0].treasury_after_kop == 114'837);
    CHECK(snapshot.steps[3].shortfall_kop == 25'163);
}

TEST_CASE("Court gift orders reject unsupported amounts and revalidate stale previews") {
    GiftScene scene;
    for (const auto rubles :
         {std::int64_t{-1}, std::int64_t{0}, std::int64_t{101}, std::numeric_limits<std::int64_t>::max()})
        CHECK_FALSE(game::court_gift_order(scene.context(), rubles));
    const auto order = game::court_gift_order(scene.context(), 1000);
    REQUIRE(order);
    const auto* payload = std::get_if<sim::cmd::GiftToEmperor>(&order->payload);
    REQUIRE(payload);
    CHECK(payload->amount_kop == 100'000);
    sim::apply(scene.world, *order, scene.context().rules);
    CHECK_FALSE(game::court_gift_order(scene.context(), 500));
    CHECK_FALSE(game::court_gift_snapshot(scene.context()).steps[1].affordable);
    CHECK(game::court_gift_order(scene.context(), 100));
}

TEST_CASE("Court gifts deny unavailable and foreign contexts without treasury disclosure") {
    GiftScene scene;
    auto ctx = scene.context();
    ctx.viewer = sim::DynastyId(0);
    for (const auto& step : game::court_gift_snapshot(ctx).steps) {
        CHECK_FALSE(step.affordable);
        CHECK_FALSE(step.treasury_kop);
        CHECK_FALSE(step.denial.empty());
    }
    CHECK_FALSE(game::court_gift_order(ctx, 100));
    ctx.viewer = sim::DynastyId(999);
    CHECK_FALSE(game::court_gift_order(ctx, 100));
    auto missing = scene.context();
    missing.rules.court = nullptr;
    CHECK_FALSE(game::court_gift_order(missing, 100));
    CHECK_FALSE(game::court_gift_snapshot(missing).steps[0].affordable);
}
