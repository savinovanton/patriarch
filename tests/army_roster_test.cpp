#include "pat/game/army_roster.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/siege.hpp"

#include <doctest/doctest.h>

#include <string_view>
#include <variant>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;
using Page = ui::ArmyRosterPage;
using Action = ui::ArmyRosterAction;
using test::army::MovementFixture;
using test::army::view_context;
}  // namespace

TEST_CASE(
    "Army roster follows live units, payroll, objectives and language without exposing foreign orders") {
    MovementFixture f;
    auto foreign = *f.world.find_army(f.id);
    foreign.id = 0;
    foreign.owner = DynastyId(1);
    const auto other = f.world.create_army(foreign);
    REQUIRE(other);
    const auto ctx = view_context(f);
    const auto hash = f.world.compute_hash();
    const auto list = pat::game::build_army_roster(ctx, Page::List, *other);
    REQUIRE(list);
    REQUIRE(list->entries.size() == 1);
    CHECK(list->selection == f.id);
    CHECK(list->entries[0].link.action == Action::Inspect);
    CHECK(list->entries[0].link.target == f.id);
    CHECK(list->actions[3].action == Action::None);
    CHECK(list->actions[4].action == Action::Map);
    CHECK_FALSE(pat::game::build_army_roster(ctx, Page::Inspector, *other));
    const auto card = pat::game::build_army_roster(ctx, Page::Inspector, f.id);
    REQUIRE(card);
    REQUIRE(card->entries.size() == 3);
    CHECK(card->entries[2].detail == list->info[2].detail);
    CHECK_FALSE(card->entries[2].explanation.label.empty());
    CHECK(card->info[0].link.action == Action::Commander);
    CHECK(card->actions[2].target == f.id);
    auto strings = test::load_alpha_localizer();
    constexpr std::string_view languages[] = {"en", "ru"};
    REQUIRE(strings.set_chain(languages) == 2);
    const auto en = pat::game::build_army_roster(view_context(f, strings), Page::List);
    REQUIRE(en);
    CHECK(en->title == "House armies");
    CHECK(en->entries.front().detail.find("troops") != std::string::npos);
    CHECK(f.world.compute_hash() == hash);
}

TEST_CASE("Army roster retains an empty house's recruitment, front and reports") {
    MovementFixture f;
    auto ctx = view_context(f);
    ctx.viewer = DynastyId(1);
    const auto list = pat::game::build_army_roster(ctx, Page::List);
    REQUIRE(list);
    CHECK(list->entries.empty());
    CHECK_FALSE(list->empty.empty());
    CHECK(list->actions[0].action == Action::None);
    CHECK(list->actions[1].action == Action::Muster);
    CHECK(list->actions[2].action == Action::Levy);
    CHECK(list->actions[5].action == Action::Reports);
    ctx.viewer = {};
    CHECK_FALSE(pat::game::build_army_roster(ctx, Page::List));
}

TEST_CASE("Army roster rechecks dispatch and recall against actual deployment and permits no foreign army") {
    MovementFixture f;
    Front north;
    north.front = kNorthFront;
    north.state = FrontState::War;
    north.call_since = north.state_since = f.world.today();
    north.pressure_x100 = 5000;
    north.enemy_x100 = 3000;
    REQUIRE(f.world.set_front(north));
    auto ctx = view_context(f);
    CHECK_FALSE(pat::game::army_front_order(ctx, f.id, true));
    const auto send = pat::game::army_front_order(ctx, f.id, false);
    REQUIRE(send);
    CHECK(std::get<cmd::AssignToFront>(send->payload).army == f.id);
    REQUIRE(validate(f.world, *send, f.content()));
    apply(f.world, *send, f.content());
    CHECK_FALSE(pat::game::army_front_order(ctx, f.id, false));
    const auto recall = pat::game::army_front_order(ctx, f.id, true);
    REQUIRE(recall);
    CHECK(std::get<cmd::RecallFromFront>(recall->payload).army == f.id);
    ctx.viewer = DynastyId(1);
    CHECK_FALSE(pat::game::army_front_order(ctx, f.id, true));
}

TEST_CASE("Army roster uses the siege id for navigation and the real leader for a legal assault") {
    MovementFixture f;
    Fortress fort;
    fort.province = ProvinceId(0);
    fort.level = 2;
    fort.garrison = fort.garrison_max = 400;
    fort.stores_days = 90;
    fort.holder = FortHolder::Rebels;
    REQUIRE(f.world.set_fortress(fort));
    const auto id =
        f.world.add_siege(opening_siege(*f.world.find_army(f.id), fort.province, f.world.today()));
    REQUIRE(id);
    const auto ctx = view_context(f);
    REQUIRE_FALSE(pat::game::army_assault_order(ctx, *id));
    const auto history = pat::game::build_army_roster(ctx, Page::Reports);
    REQUIRE(history);
    CHECK(history->entries.empty());
    REQUIRE(history->secondary_entries.size() == 1);
    CHECK(history->secondary_entries.front().link.target == *id);
    auto siege = *f.world.find_siege(*id);
    siege.progress_pm = 466;
    siege.stage = SiegeStage::Breached;
    REQUIRE(f.world.update_siege(siege));
    const auto order = pat::game::army_assault_order(ctx, *id);
    REQUIRE(order);
    REQUIRE(validate(f.world, *order, f.content()));
    apply(f.world, *order, f.content());
    CHECK(f.world.find_siege(*id)->assault_ordered == Siege::kAssaultOrdered);
    CHECK_FALSE(pat::game::army_assault_order(ctx, *id));
}
