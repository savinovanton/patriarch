#include "pat/game/army_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/siege.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <utility>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using test::army::MovementFixture;

SiegeId invest(MovementFixture& f,
               bool artillery = true,
               ProvinceId province = ProvinceId(0),
               DynastyId owner = DynastyId(0)) {
    auto unit = *f.world.find_army(f.id);
    const bool change_owner = unit.owner != owner;
    unit.owner = owner;
    unit.province = province;
    unit.comp = {2400, 0, artillery ? 100U : 0U, 0};
    unit.experience = 10;
    unit.morale_x100 = 9000;
    unit.supply_x100 = 10000;
    if (change_owner) {
        REQUIRE(f.world.remove_army(f.id));
        const auto created = f.world.create_army(unit);
        REQUIRE(created);
        f.id = unit.id = *created;
    } else {
        REQUIRE(f.world.update_army(unit));
    }
    Fortress fort;
    fort.province = province;
    fort.level = 2;
    fort.holder = FortHolder::Rebels;
    fort.garrison = fort.garrison_max = 400;
    fort.stores_days = 90;
    REQUIRE(f.world.set_fortress(fort));
    const auto id = f.world.add_siege(opening_siege(unit, province, f.world.today()));
    REQUIRE(id);
    return *id;
}

void foreign_territory(MovementFixture& f) {
    for (std::uint32_t p = 1; p < 5; ++p)
        f.world.set_province_owner(ProvinceId(p), DynastyId(1));
}
}  // namespace

TEST_CASE("Siege view MIL-A4 forecasts eight weeks with artillery and thirteen without") {
    for (const bool artillery : {false, true}) {
        CAPTURE(artillery);
        MovementFixture f(Date::from_ymd(1703, 5, 1));
        auto rules = std::make_shared<ArmyRules>(*f.config.army_rules);
        rules->siege_besieger_loss_pm = 0;
        rules->siege_garrison_loss_pm = 0;
        rules->siege_hunger_loss_pm = 0;
        f.config.army_rules = std::move(rules);
        const auto id = invest(f, artillery);
        const auto view = pat::game::build_siege_view(test::army::view_context(f), id);
        REQUIRE(view);
        CHECK(view->id == id);
        CHECK(view->province == 0);
        CHECK(view->garrison == 400);
        CHECK(view->level == 2);
        CHECK(view->wall_pm == 1000);
        CHECK(view->stores_days == 90);
        CHECK(view->progress_pm == 0);
        CHECK(view->next_progress_pm == (artillery ? 101 : 65));
        CHECK(view->weeks_to_surrender == (artillery ? 8U : 13U));
        CHECK(view->stage == test::ui_localizer().format("army.siege.investing"));
        CHECK_FALSE(view->place.empty());
        CHECK_FALSE(view->besieger.empty());
        CHECK_FALSE(view->progress.label.empty());
        CHECK_FALSE(view->can_assault);
        CHECK_FALSE(view->denial.empty());
        CHECK(view->loss_multiplier_pm == 3000);
    }
}

TEST_CASE("Siege view uses the shared eligibility and 18300/18320 forecasts without mutation") {
    MovementFixture f;
    const auto id = invest(f);
    auto fort = *f.world.find_fortress(ProvinceId(0));
    fort.wall_pm = 600;
    REQUIRE(f.world.set_fortress(fort));
    auto siege = *f.world.find_siege(id);
    siege.progress_pm = 466;
    siege.stage = SiegeStage::Breached;
    siege.losses_besieger = 35;
    siege.losses_garrison = 80;
    REQUIRE(f.world.update_siege(siege));
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    economy::Breakdown progress, assault;
    std::optional<unsigned> weeks;
    const auto expected_week = siege_forecast(f.world, *f.config.army_rules, id, &progress, &weeks);
    const auto expected_assault =
        assault_forecast(f.world, *f.config.army_rules, id, f.config.army_routes.get(), &assault);
    REQUIRE(expected_week);
    REQUIRE(expected_assault);
    const auto view = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(view);
    CHECK(view->can_assault ==
          check_siege(f.world, DynastyId(0), {f.id, ProvinceId(0), 2}, f.config.army_rules.get()).empty());
    CHECK(view->can_assault);
    CHECK(view->denial.empty());
    CHECK(view->stage == test::ui_localizer().format("army.siege.breached"));
    CHECK(view->besieger_losses == 35);
    CHECK(view->garrison_losses == 80);
    CHECK(view->weeks_to_surrender == weeks);
    CHECK(view->next_progress_pm == expected_week->siege.progress_pm);
    CHECK(view->progress == pat::game::army_explanation(test::army::view_context(f), progress));
    CHECK(view->victory_pm == expected_assault->p_win_pm);
    CHECK(view->loss_multiplier_pm == assault_loss_multiplier(*f.config.army_rules, fort.wall_pm));
    CHECK(view->assault == pat::game::army_explanation(test::army::view_context(f), assault));
    CHECK_FALSE(view->assault.label.empty());
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
    siege.assault_ordered = 1;
    REQUIRE(f.world.update_siege(siege));
    const auto ordered = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(ordered);
    CHECK(ordered->ordered);
    CHECK_FALSE(ordered->can_assault);
    CHECK_FALSE(ordered->denial.empty());
    CHECK_FALSE(ordered->weeks_to_surrender);
    CHECK(ordered->denial == test::ui_localizer().format("ui.army.view.assault_queued"));
    siege.assault_ordered = Siege::kAssaultRepulsed;
    siege.last_week = f.world.today();
    REQUIRE(f.world.update_siege(siege));
    const auto cooldown = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(cooldown);
    CHECK_FALSE(cooldown->ordered);
    CHECK_FALSE(cooldown->can_assault);
    CHECK(cooldown->denial.find(pat::game::format_date(test::ui_localizer(), f.world.today() + 7)) !=
          std::string::npos);
    for (int day = 0; day < 7; ++day)
        (void)f.world.advance_day();
    const auto recovered = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(recovered);
    CHECK(recovered->can_assault);
    CHECK(recovered->denial.empty());
}

TEST_CASE("Siege view permits own remote investments and hides unseen foreign sieges") {
    MovementFixture own;
    foreign_territory(own);
    const auto own_id = invest(own, true, ProvinceId(3));
    CHECK_FALSE(pat::game::visible_military_province(test::army::view_context(own), ProvinceId(3)));
    CHECK(pat::game::build_siege_view(test::army::view_context(own), own_id).has_value());
    MovementFixture foreign;
    foreign_territory(foreign);
    const auto foreign_id = invest(foreign, true, ProvinceId(3), DynastyId(1));
    CHECK_FALSE(pat::game::build_siege_view(test::army::view_context(foreign), foreign_id));
}

TEST_CASE("Visible foreign siege omits intent and own-command forecasts and never enables assault") {
    MovementFixture f;
    foreign_territory(f);
    const auto id = invest(f, true, ProvinceId(1), DynastyId(1));
    const auto view = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(view);
    CHECK(view->province == 1);
    CHECK(view->garrison == 400);
    CHECK_FALSE(view->can_assault);
    CHECK(view->denial == test::ui_localizer().format("army.denial.not_owner"));
    CHECK_FALSE(view->ordered);
    CHECK_FALSE(view->weeks_to_surrender);
    CHECK_FALSE(view->victory_pm);
    CHECK_FALSE(view->loss_multiplier_pm);
    CHECK(view->progress.label.empty());
    CHECK(view->assault.label.empty());
    auto siege = *f.world.find_siege(id);
    siege.assault_ordered = 1;
    REQUIRE(f.world.update_siege(siege));
    const auto ordered = pat::game::build_siege_view(test::army::view_context(f), id);
    REQUIRE(ordered);
    CHECK_FALSE(ordered->ordered);
    CHECK(ordered->weeks_to_surrender == view->weeks_to_surrender);
    CHECK(ordered->next_progress_pm == view->next_progress_pm);
    CHECK(ordered->victory_pm == view->victory_pm);
    CHECK(ordered->assault == view->assault);
}

TEST_CASE("Siege view rejects missing records and unavailable viewers") {
    MovementFixture f;
    const auto id = invest(f);
    CHECK_FALSE(pat::game::build_siege_view(test::army::view_context(f), id + 1));
    auto unavailable = test::army::view_context(f);
    unavailable.viewer = {};
    CHECK_FALSE(pat::game::build_siege_view(unavailable, id));
}
