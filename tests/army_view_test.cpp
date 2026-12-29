#include "pat/game/army_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/upkeep_cost.hpp"

#include <doctest/doctest.h>

#include <array>
#include <string_view>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using test::army::MovementFixture;
using test::army::view_context;
}  // namespace

TEST_CASE("Army bridge lists the viewer's regiments and prices exactly the same composition as payroll") {
    MovementFixture f;
    auto first = *f.world.find_army(f.id);
    first.comp = {1800, 200, 0, 0};
    first.experience = 30;
    first.morale_x100 = 8734;
    REQUIRE(f.world.update_army(first));
    auto other = first;
    other.id = 0;
    other.tag = ArmyTag::Levy;
    other.comp = {500, 0, 0, 100};
    other.levy_until = f.world.today() + 90;
    const auto levy = f.world.create_army(other);
    REQUIRE(levy);
    auto foreign = first;
    foreign.id = 0;
    foreign.owner = DynastyId(1);
    const auto stranger = f.world.create_army(foreign);
    REQUIRE(stranger);
    const auto ctx = view_context(f);
    REQUIRE(pat::game::visible_army(ctx, *stranger));
    const auto hash = f.world.compute_hash();
    const auto rng = f.world.rng().save();
    const auto list = pat::game::build_army_list_view(ctx);
    REQUIRE(list.available);
    REQUIRE(list.units.size() == 2);
    CHECK(list.units.front().id == f.id);
    CHECK(list.units.back().id == *levy);
    CHECK(list.troops == 2600);
    CHECK(list.upkeep_kop == 104850);
    CHECK_FALSE(list.units.back().warnings.empty());
    CHECK_FALSE(pat::game::build_army_view(ctx, *stranger));
    CHECK_FALSE(pat::game::build_army_view(ctx, 0));
    const auto detail = pat::game::build_army_view(ctx, f.id, {{}, {}, 147});
    REQUIRE(detail);
    CHECK(detail->row.composition == first.comp);
    CHECK(detail->row.morale_x100 == first.morale_x100);
    CHECK(detail->row.orders == list.units.front().orders);
    CHECK(detail->quality == first.quality);
    CHECK(detail->experience == first.experience);
    CHECK(detail->panel.revision == 147);
    CHECK(detail->panel.regiment == std::to_string(f.id));
    CHECK(detail->panel.strength == 2000);
    CHECK(detail->panel.morale == 87);
    CHECK(detail->panel.supply == 90);
    CHECK(detail->panel.composition.find("Пехота") != std::string::npos);
    CHECK(detail->panel.composition.find("Кавалерия") != std::string::npos);
    CHECK(detail->panel.composition.find("Артиллерия") == std::string::npos);
    CHECK_FALSE(detail->panel.commander);
    CHECK(detail->panel.commander_summary == ctx.loc.format("ui.army.view.vacant"));
    REQUIRE(detail->supply);
    economy::Breakdown monthly;
    CHECK(detail->upkeep_kop == army_upkeep(*f.config.army_rules, first, &monthly));
    CHECK(detail->upkeep_kop == list.upkeep_kop);
    CHECK(monthly.is_consistent());
    CHECK(detail->upkeep == pat::game::army_explanation(ctx, monthly));
    CHECK_FALSE(detail->upkeep.terms.empty());
    CHECK(f.world.compute_hash() == hash);
    CHECK(f.world.rng().save() == rng);
    auto invalid = ctx;
    invalid.viewer = {};
    CHECK_FALSE(pat::game::build_army_list_view(invalid).available);
    CHECK_FALSE(pat::game::build_army_view(invalid, f.id));
}

TEST_CASE("Army bridge reads warnings and order labels from both closed alpha languages") {
    MovementFixture f;
    auto unit = *f.world.find_army(f.id);
    unit.flags = kArmyUnreliable;
    unit.pay_arrears_months = 3;
    unit.supply_x100 = 4700;
    REQUIRE(f.world.update_army(unit));
    auto loc = test::load_alpha_localizer();
    for (const auto& key : loc.keys("ru")) {
        if (key.starts_with("ui.army.") || key.starts_with("army.")) {
            CAPTURE(key);
            CHECK(loc.contains("en", key));
        }
    }
    const auto russian = pat::game::build_army_view(view_context(f, loc), f.id);
    REQUIRE(russian);
    REQUIRE(russian->row.warnings.size() == 3);
    CHECK(russian->row.warnings[1].find("3 месяца") != std::string::npos);
    const std::array<std::string_view, 1> english{"en"};
    REQUIRE(loc.set_chain(english) == 1);
    const auto view = pat::game::build_army_view(view_context(f, loc), f.id);
    REQUIRE(view);
    REQUIRE(view->row.warnings.size() == 3);
    CHECK(view->row.warnings[1].find("3 months") != std::string::npos);
    CHECK(view->row.warnings[2] == loc.format("ui.army.view.shortage"));
    CHECK(view->panel.composition.find("Infantry") != std::string::npos);
    CHECK(view->panel.commander_summary == "No commander assigned");
    CHECK(view->row.orders == "Awaiting orders");
    CHECK(view->row.location == "Province 1");
    CHECK(view->panel.title == "Regiment #" + std::to_string(f.id));
    unit.flags = kArmyTraining;
    unit.pay_arrears_months = 0;
    unit.ready_on = f.world.today() + 30;
    unit.supply_x100 = 9000;
    REQUIRE(f.world.update_army(unit));
    const auto training = pat::game::build_army_list_view(view_context(f, loc));
    REQUIRE(training.units.size() == 1);
    REQUIRE(training.units.front().warnings.size() == 1);
    CHECK(training.units.front().warnings.front().find(pat::game::format_date(loc, unit.ready_on)) !=
          std::string::npos);
}
