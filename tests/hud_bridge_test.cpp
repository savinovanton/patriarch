// The economy -> top bar bridge (E9-T20, US-9.9): the numbers of game::make_hud equal the tables of the
// World.

#include "pat/game/court_spending_view.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/production.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/economy/systems.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>

#include "state_sections_fixture.hpp"
#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using sim::Date;
using sim::DynastyId;
using sim::ProvinceId;
using sim::World;
using sim::economy::AccountRef;
using sim::economy::Group;
using sim::economy::Kopecks;
using sim::economy::LedgerCode;

const sim::economy::EconomyRules& rules() {
    static const sim::economy::EconomyRules value = sim::economy::EconomyRules::defaults();
    return value;
}

/// Three dynasties and `provinces` provinces (owner of province `p` is dynasty `p % 3`, population
/// `(p + 1) * 7.5` thousand at the start), economy on, the world starts on 31 December 1702.
World make_world(std::uint32_t provinces) {
    World world(Date::from_ymd(1702, 12, 31), 5);
    for (std::uint32_t d = 0; d < 3; ++d) {
        (void)world.create_dynasty(core::StringId(1 + d));
    }
    for (std::uint32_t p = 0; p < provinces; ++p) {
        (void)world.create_province(core::StringId(100 + p), DynastyId(p % 3), core::Fixed32::from_int(1));
    }
    REQUIRE(world.enable_economy());
    for (std::uint32_t p = 0; p < provinces; ++p) {
        (void)world.set_group_size(ProvinceId(p), Group::Peasants, 7'000 * (p + 1));
        (void)world.set_group_size(ProvinceId(p), Group::Townsfolk, 500 * (p + 1));
        world.economy_columns_mut().tax_policy[p] = static_cast<std::uint8_t>(rules().tax.default_level);
    }
    return world;
}

World make_dynasty_world(DynastyId player) {
    World world = make_world(3);
    REQUIRE(world.enable_dynasty_mode());
    sim::CharacterInit head;
    head.dynasty = player;
    head.birth_date = Date::from_ymd(1670, 1, 1);
    const auto id = world.create_character(head);
    REQUIRE(id.valid());
    REQUIRE(world.set_dynasty_head(player, id));
    return world;
}

}  // namespace

TEST_CASE("court spending: petition options use the live rate and stop at the current cap") {
    auto influence = sim::InfluenceRules::defaults();
    const auto board = game::petition_review(influence, 6400);
    REQUIRE(board.steps.size() == 4);
    CHECK(board.per_weight_x100 == 200);
    CHECK(board.max_spend_x100 == 3000);
    CHECK(board.steps.back().balance_after_x100 == 3400);
    CHECK(board.steps.back().weight_bonus == 15);

    influence.petition_x100_per_utility = 125;
    influence.petition_max_utility = 2;
    const auto short_by_one = game::petition_review(influence, 249);
    REQUIRE(short_by_one.steps.size() == 3);
    CHECK(short_by_one.steps[1].influence_x100 == 125);
    CHECK(short_by_one.steps[1].balance_after_x100 == 124);
    CHECK_FALSE(short_by_one.steps.back().available);
    CHECK(short_by_one.steps.back().shortfall_x100 == 1);
    CHECK(short_by_one.steps.back().balance_after_x100 == 249);
    influence.petition_max_utility = 0;
    const auto free_only = game::petition_review(influence, 0);
    REQUIRE(free_only.steps.size() == 1);
    CHECK(free_only.steps.front().available);
    CHECK(free_only.steps.front().influence_x100 == 0);
}

TEST_CASE("court spending: the three parts of a quoted order use the same player's accounts") {
    const DynastyId player(1);
    auto world = make_dynasty_world(player);
    REQUIRE(world.set_initial_treasury(AccountRef::of(player), 325));
    REQUIRE(world.add_influence(player, 150, sim::InfluenceReason::Start) == 150);
    const auto favor = world.court_favor_x100(player);
    const auto before = world.compute_hash();
    ui::DepartmentOrder order;
    order.denial = "Not in office";
    game::set_order_price(order, world, player, {400, 151, favor + 2, 0});
    REQUIRE(order.cost);
    REQUIRE(order.shortfall);
    CHECK(order.cost->money_kop == 400);
    CHECK(order.shortfall->money_kop == 75);
    CHECK(order.shortfall->influence_x100 == 1);
    CHECK(order.shortfall->favor_x100 == 2);
    game::set_order_price(order, world, player, {325, 150, favor, 0});
    REQUIRE(order.shortfall);
    CHECK(order.shortfall->money_kop == 0);
    CHECK(order.shortfall->influence_x100 == 0);
    CHECK(order.shortfall->favor_x100 == 0);
    CHECK(order.denial == "Not in office");
    CHECK_FALSE(order.available);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("hud bridge: kopecks become whole roubles, truncated toward zero") {
    CHECK(game::kopecks_to_roubles(0) == 0);
    CHECK(game::kopecks_to_roubles(1'248'099) == 12'480);
    CHECK(game::kopecks_to_roubles(99) == 0);
    CHECK(game::kopecks_to_roubles(-50) == 0);
    CHECK(game::kopecks_to_roubles(-1'250) == -12);
    CHECK(game::kopecks_to_roubles(sim::economy::kMaxTreasuryKop) == 10'000'000'000'000);
}

TEST_CASE("hud bridge: the house in the genitive") {
    CHECK(game::clan_genitive("Шереметевы") == "Шереметевых");
    CHECK(game::clan_genitive("Голицыны") == "Голицыных");
    CHECK(game::clan_genitive("Одоевские") == "Одоевских");
    CHECK(game::clan_genitive("Стрешневы 2") == "Стрешневых 2");
    CHECK(game::clan_genitive("Без рода") == "Без рода");
}

TEST_CASE("hud bridge: a world without the economy keeps the placeholder HUD") {
    World plain(Date::from_ymd(1702, 12, 31), 5);
    const DynastyId d = plain.create_dynasty(core::StringId(1));
    (void)plain.create_province(core::StringId(100), d, core::Fixed32::from_int(94));
    REQUIRE_FALSE(plain.economy_present());
    const ui::HudSnapshot expected = ui::make_test_hud();
    const ui::HudSnapshot hud = game::make_hud(plain, d);
    CHECK(hud.house == expected.house);
    REQUIRE(hud.resources.size() == expected.resources.size());
    for (std::size_t i = 0; i < hud.resources.size(); ++i) {
        CHECK(hud.resources[i].key == expected.resources[i].key);
        CHECK(hud.resources[i].value == expected.resources[i].value);
        CHECK(hud.resources[i].delta == expected.resources[i].delta);
    }
    CHECK(hud.holdings.empty());

    // an economy world with an invalid or unknown dynasty is the placeholder as well
    const World world = make_world(3);
    CHECK(game::make_hud(world, DynastyId()).house == expected.house);
    CHECK(game::make_hud(world, DynastyId(99)).house == expected.house);
}

TEST_CASE("hud bridge: treasury is the balance in roubles, the delta is the last closed month") {
    World world = make_world(6);
    const AccountRef d1 = AccountRef::of(DynastyId(1));
    const AccountRef d2 = AccountRef::of(DynastyId(2));

    // before the first close there is no month to compare: the delta is 0
    (void)world.post_money(d1, LedgerCode::Adjustment, 1'000'000);
    ui::HudSnapshot hud = game::make_hud(world, DynastyId(1));
    CHECK(hud.resources[0].key == "treasury");
    CHECK(hud.resources[0].value == 10'000);
    CHECK(hud.resources[0].delta == 0);

    // a month with +12 480.99 net (the deposit included) closes; a posting of the open month changes the
    // balance only
    (void)world.post_money(d1, LedgerCode::TaxPeasants, 300'099);
    (void)world.post_money(d1, LedgerCode::BuildingUpkeep, -52'000);
    (void)world.post_money(d2, LedgerCode::Adjustment, 5'000);
    (void)world.post_money(d2, LedgerCode::CourtUpkeep, -85'000);  // debt
    REQUIRE(world.close_ledger_month(Date::from_ymd(1703, 1, 1)));
    (void)world.post_money(d1, LedgerCode::HoldingIncome, 4'321);

    hud = game::make_hud(world, DynastyId(1));
    const sim::economy::AccountTable& accounts = world.economy().accounts;
    const std::size_t row1 = *world.resolve_account(d1);
    CHECK(hud.resources[0].value == accounts.treasury(row1) / 100);
    CHECK(hud.resources[0].value == 12'524);  // 12 480.99 + 43.21 = 12 524.20
    CHECK(hud.resources[0].delta == sim::economy::AccountTable::sum(accounts.ring_lines(row1, 0)) / 100);
    CHECK(hud.resources[0].delta == 12'480);

    // a negative balance and a negative month
    hud = game::make_hud(world, DynastyId(2));
    const std::size_t row2 = *world.resolve_account(d2);
    CHECK(hud.resources[0].value == accounts.treasury(row2) / 100);
    CHECK(hud.resources[0].value == -800);
    CHECK(hud.resources[0].delta == -800);
}

TEST_CASE("hud bridge: holdings are the provinces of the player with the population of the table") {
    World world = make_world(7);
    const DynastyId player(1);
    game::HudOptions options;
    options.province_name = [](ProvinceId province) { return "P" + std::to_string(province.index()); };
    const ui::HudSnapshot hud = game::make_hud(world, player, options);
    CHECK(hud.house == game::clan_genitive(game::dynasty_name(player)));

    const auto owned = world.provinces_of(player);
    REQUIRE(hud.holdings.size() == owned.size());
    REQUIRE(owned.size() == 2);  // provinces 1 and 4
    for (std::size_t i = 0; i < owned.size(); ++i) {
        CHECK(hud.holdings[i].id == owned[i].index());
        CHECK(hud.holdings[i].name == "P" + std::to_string(owned[i].index()));
        CHECK(hud.holdings[i].population == world.provinces().population[owned[i].index()].to_int());
    }
    // 7 000 + 500 people per step: province 1 has 15 000, province 4 has 37 500 -> 15 and 37 thousand
    CHECK(hud.holdings[0].population == 15);
    CHECK(hud.holdings[1].population == 37);

    // no names: empty, the window falls back to the number
    CHECK(game::make_hud(world, player).holdings[0].name.empty());
}

TEST_CASE("hud bridge: grain is the sum of the granaries of the player, the delta follows the rules") {
    World world = make_world(6);
    const DynastyId player(0);  // provinces 0 and 3
    auto columns = world.economy_columns_mut();
    columns.grain_stock[0] = core::Fixed32::from_int(120);
    columns.grain_stock[3] =
        core::Fixed32::from_int(30) + core::Fixed32::from_raw(core::Fixed32::one_raw / 2);
    columns.grain_stock[1] = core::Fixed32::from_int(999);  // somebody else's granary

    ui::HudSnapshot hud = game::make_hud(world, player);
    CHECK(hud.grain.stock == 150);  // 150.5 units, truncated
    CHECK(hud.grain.delta == 0);    // no rules: no delta

    // With the rules the delta is what one month of the simulation functions does to the granaries.
    game::HudOptions options;
    options.rules = &rules();
    hud = game::make_hud(world, player, options);
    World month = world;
    const sim::economy::StaticPriceSource prices(rules().production);
    std::int64_t before = 0;
    std::int64_t after = 0;
    for (const ProvinceId province : world.provinces_of(player)) {
        before += world.economy().provinces.grain_stock[province.index()].raw();
        (void)sim::economy::step_province_production(month, rules(), prices, province);
        after += month.economy().provinces.grain_stock[province.index()].raw();
    }
    CHECK(after != before);  // the scenario really moves the granaries
    CHECK(hud.grain.delta == (after - before) / sim::economy::kQuantityOne);
    CHECK(hud.grain.stock == 150);

    // somebody else's granary does not count
    CHECK(game::make_hud(world, DynastyId(1), options).grain.stock == 999);
}

TEST_CASE("hud bridge: militia is the reserve of recruits out of the reserve plus the pools") {
    World world = make_world(6);
    auto columns = world.economy_columns_mut();
    columns.manpower_reserve[2] = 1'240;
    columns.recruit_pool[2] = 300;  // province 2 belongs to dynasty 2
    columns.recruit_pool[5] = 60;   // so does province 5
    columns.recruit_pool[0] = 999;  // dynasty 0

    const ui::HudSnapshot hud = game::make_hud(world, DynastyId(2));
    const ui::HudResource& militia = hud.resources[4];
    CHECK(militia.key == "militia");
    CHECK(militia.value == 1'240);
    CHECK(militia.capacity == 1'600);
    CHECK(militia.note == ui::HudNote::Capacity);
    // the stubs of E7/E31 stay
    const ui::HudSnapshot stub = ui::make_test_hud();
    for (const std::size_t i : {1U, 2U, 3U}) {
        CHECK(hud.resources[i].key == stub.resources[i].key);
        CHECK(hud.resources[i].value == stub.resources[i].value);
    }
}

TEST_CASE("hud bridge: after months of the simulation the numbers still equal the tables and the world is "
          "untouched") {
    sim::Simulation simulation(make_world(9));
    sim::economy::install_economy_systems(simulation, rules());
    simulation.run_days(75);
    const World& world = simulation.world();
    REQUIRE(world.economy().meta.closed_months >= 2);
    const std::uint64_t hash = world.compute_hash().total;

    game::HudOptions options;
    options.rules = &rules();
    for (std::uint32_t d = 0; d < 3; ++d) {
        const AccountRef account = AccountRef::of(DynastyId(d));
        const std::size_t row = *world.resolve_account(account);
        const ui::HudSnapshot hud = game::make_hud(world, DynastyId(d), options);
        CHECK(hud.resources[0].value == world.treasury(account) / 100);
        CHECK(hud.resources[0].delta ==
              sim::economy::AccountTable::sum(world.economy().accounts.ring_lines(row, 0)) / 100);
        std::int64_t grain_raw = 0;
        for (const ProvinceId province : world.provinces_of(DynastyId(d))) {
            grain_raw += world.economy().provinces.grain_stock[province.index()].raw();
        }
        CHECK(hud.grain.stock == grain_raw / sim::economy::kQuantityOne);
        CHECK(hud.holdings.size() == world.provinces_of(DynastyId(d)).size());
        CHECK(hud.resources[4].value == world.economy().dynasties.manpower_reserve[d]);
    }
    CHECK(world.compute_hash().total == hash);
}

TEST_CASE("hud bridge: dynasty influence truncates the balance and rounds the simulation forecast") {
    const DynastyId player(0);
    World world = make_dynasty_world(player);
    REQUIRE(world.add_influence(player, 1779, sim::InfluenceReason::Start) == 1779);
    auto influence = sim::InfluenceRules::defaults();
    influence.house_x100 = 150;
    influence.rank_x100.fill(0);
    influence.favor_permille = 0;
    influence.unity_x100_per_point = 0;
    influence.arrears_x100 = 300;
    std::int32_t expected_x100 = 150;
    std::int64_t expected_delta = 2;
    SUBCASE("positive half point") {}
    SUBCASE("negative half point") {
        REQUIRE(world.post_money(AccountRef::of(player), LedgerCode::CourtUpkeep, -100) == -100);
        expected_x100 = -150;
        expected_delta = -2;
    }
    const auto hash = world.compute_hash();
    const auto without_rules = game::make_hud(world, player);
    REQUIRE(without_rules.resources[2].key == "influence");
    CHECK(without_rules.resources[2].ready);
    CHECK(without_rules.resources[2].value == 17);
    CHECK(without_rules.resources[2].delta == 0);

    const auto marriage = sim::MarriageRules::defaults();
    const auto& loc = test::ui_localizer();
    const game::HudOptions options{.influence = &influence, .marriage = &marriage, .loc = &loc};
    const auto model = sim::influence_income(world, influence, marriage, player);
    REQUIRE(model.delta_x100 == expected_x100);
    const auto hud = game::make_hud(world, player, options);
    const auto& projected = hud.resources[2];
    CHECK(projected.key == "influence");
    CHECK(projected.ready);
    CHECK(projected.note == ui::HudNote::Delta);
    CHECK(projected.value == 17);
    CHECK(projected.delta == expected_delta);
    CHECK_FALSE(projected.tip.label.empty());
    CHECK(hud.influence_balance == game::format_decimal(loc, 1779, 2));
    const auto council = game::succession_hud(loc, world, {.influence = &influence, .marriage = &marriage});
    CHECK(council.resources[2].delta == expected_delta);
    CHECK(council.influence_balance == hud.influence_balance);
    CHECK(hud.influence_notice == ui::InfluenceNotice::None);
    const auto house_term = loc.format("influence.term.code_15301");
    CHECK(std::ranges::any_of(projected.tip.terms, [&](const ui::Explanation& term) {
        return term.label == house_term &&
               term.value == game::format_breakdown_value(loc, sim::economy::Unit::Hundredths, 150, true);
    }));
    CHECK(world.compute_hash() == hash);
}

TEST_CASE("hud bridge: influence notices follow the player's balance and actual cap loss") {
    const DynastyId player(0);
    const DynastyId other(1);
    World world = make_dynasty_world(player);
    REQUIRE(world.add_influence(other, 1700, sim::InfluenceReason::Start) == 1700);
    auto hud = game::make_hud(world, player);
    CHECK_FALSE(hud.resources[2].ready);
    CHECK(hud.influence_notice == ui::InfluenceNotice::None);

    auto influence = sim::InfluenceRules::defaults();
    influence.cap_base_x100 = 1800;
    influence.cap_per_rank_x100 = 0;
    influence.house_x100 = 150;
    influence.rank_x100.fill(0);
    influence.favor_permille = 0;
    influence.unity_x100_per_point = 0;
    const auto marriage = sim::MarriageRules::defaults();
    const game::HudOptions options{.influence = &influence, .marriage = &marriage};

    hud = game::make_hud(world, player, options);
    CHECK(hud.resources[2].ready);
    CHECK(hud.influence_notice == ui::InfluenceNotice::Empty);

    REQUIRE(world.add_influence(player, 1650, sim::InfluenceReason::Start) == 1650);
    REQUIRE(sim::influence_income(world, influence, marriage, player).lost_x100 == 0);
    CHECK(game::make_hud(world, player, options).influence_notice == ui::InfluenceNotice::None);

    REQUIRE(world.add_influence(player, 1, sim::InfluenceReason::Event) == 1);
    REQUIRE(sim::influence_income(world, influence, marriage, player).lost_x100 == 1);
    CHECK(game::make_hud(world, player, options).influence_notice == ui::InfluenceNotice::NearLimit);
    CHECK(game::make_hud(world, player).influence_notice == ui::InfluenceNotice::None);
}

TEST_CASE("hud bridge: influence history and recent costs are newest first and scoped to the player") {
    const DynastyId player(0);
    const DynastyId other(1);
    World world = make_dynasty_world(player);
    REQUIRE(world.add_influence(player, 3000, sim::InfluenceReason::Start) == 3000);
    REQUIRE(world.add_influence(other, 3000, sim::InfluenceReason::Start) == 3000);
    REQUIRE(world.add_influence(player, -100, sim::InfluenceReason::GiftToMember) == -100);
    (void)world.advance_day();
    for (const int expense : {-200, -300, -400, -500}) {
        REQUIRE(world.add_influence(player, expense, sim::InfluenceReason::PetitionPush) == expense);
    }
    REQUIRE(world.add_influence(player, 200, sim::InfluenceReason::Event) == 200);
    REQUIRE(world.add_influence(other, -900, sim::InfluenceReason::PortfolioOrder) == -900);
    REQUIRE(world.add_influence(player, -350, sim::InfluenceReason::MediationSoften) == -350);
    const auto hash = world.compute_hash();
    const auto& loc = test::ui_localizer();
    const auto influence = sim::InfluenceRules::defaults();
    const auto marriage = sim::MarriageRules::defaults();

    const auto hud =
        game::make_hud(world, player, {.influence = &influence, .marriage = &marriage, .loc = &loc});
    const auto& history = hud.influence_history;
    REQUIRE(history.size() == 8);
    CHECK(history[0].reason_key == ui::InfluenceEntry::kMediation);
    CHECK(history[0].day == 1);
    CHECK(history[0].month_key == "ui.month.january");
    CHECK(history[0].amount == game::format_decimal(loc, -350, 2, true));
    CHECK(history[1].reason_key == ui::InfluenceEntry::kEvent);
    CHECK(history[6].reason_key == ui::InfluenceEntry::kGift);
    CHECK(history[6].day == 31);
    CHECK(history[6].month_key == "ui.month.december");
    const std::array expected_history{-4, 2, -5, -4, -3, -2, -1, 30};
    for (std::size_t i = 0; i < history.size(); ++i) {
        CHECK(history[i].delta == expected_history[i]);
    }

    const auto& terms = hud.resources[2].tip.terms;
    const auto spending =
        std::ranges::find(terms, loc.format("ui.hud.influence.recent_spending"), &ui::Explanation::label);
    REQUIRE(spending != terms.end());
    const std::array expected_expenses{-350, -500, -400, -300, -200};
    REQUIRE(spending->terms.size() == expected_expenses.size());
    CHECK(spending->terms.front().label == loc.format(ui::InfluenceEntry::kMediation));
    for (std::size_t i = 0; i < spending->terms.size(); ++i) {
        CHECK(spending->terms[i].value == game::format_decimal(loc, expected_expenses[i], 2, true));
    }
    CHECK(world.compute_hash() == hash);
}

TEST_CASE("hud bridge: prestige uses the last thirty days of the player's prestige changes") {
    const DynastyId player(0);
    World world = make_dynasty_world(player);
    using core::Fixed32;
    world.add_prestige(player, Fixed32::from_int(17), sim::kStandingReasonUnspecified);
    (void)world.advance_day();
    world.add_prestige(player, Fixed32::from_ratio(7, 2), sim::kStandingReasonUnspecified);
    for (int day = 0; day < 29; ++day) {
        (void)world.advance_day();
    }
    world.add_prestige(player, Fixed32::from_ratio(-3, 2), sim::kStandingReasonUnspecified);
    world.add_prestige(DynastyId(1), Fixed32::from_int(11), sim::kStandingReasonUnspecified);
    world.add_honor(player, 5);
    const auto hash = world.compute_hash();
    const auto& loc = test::ui_localizer();

    const auto hud = game::make_hud(world, player, {.loc = &loc});
    const auto& prestige = hud.resources[1];
    CHECK(prestige.key == "prestige");
    CHECK(prestige.ready);
    CHECK(prestige.note == ui::HudNote::Delta);
    CHECK(prestige.value == 69);
    CHECK(prestige.delta == 2);
    CHECK_FALSE(prestige.tip.label.empty());
    const auto& piety = hud.resources[3];
    CHECK(piety.key == "piety");
    CHECK_FALSE(piety.ready);
    CHECK(piety.note == ui::HudNote::Caption);
    CHECK_FALSE(piety.tip.label.empty());
    CHECK(world.compute_hash() == hash);
}

TEST_CASE("hud bridge: suspicion, discord and debt alerts follow their thresholds and priority") {
    const DynastyId player(0);
    World world = make_dynasty_world(player);
    sim::crisis::Realm realm;
    realm.enabled = 1;
    realm.emperor = world.dynasties().head[player.index()];
    realm.throne_house = player;
    realm.line_house = player;
    realm.reign_start = world.today();
    REQUIRE(world.set_crisis_realm(realm));
    REQUIRE(world.set_crisis_suspicion({player, 1900, 0, world.today()}));
    world.set_dynasty_unity(player, core::Fixed32::from_int(30));
    CHECK(game::make_hud(world, player).alerts.empty());

    REQUIRE(world.set_crisis_suspicion({player, 2100, 1, world.today()}));
    world.set_dynasty_unity(player, core::Fixed32::from_int(29));
    REQUIRE(world.post_money(AccountRef::of(player), LedgerCode::CourtUpkeep, -50) == -50);
    const auto hash = world.compute_hash();

    const auto hud = game::make_hud(world, player);
    REQUIRE(hud.alerts.size() == 3);
    CHECK(hud.alerts[0].key == ui::HudAlert::kSuspicion);
    CHECK(hud.alerts[1].key == ui::HudAlert::kDiscord);
    CHECK(hud.alerts[2].key == ui::HudAlert::kDebt);
    CHECK(world.compute_hash() == hash);
}

TEST_CASE("hud bridge: the solitary M1 founder shortcut survives a restore and respects search guards") {
    const DynastyId player(0);
    const auto make_founder = [&](std::string scenario = "m1", bool identified = true, bool founded = true) {
        auto world = make_dynasty_world(player);
        sim::game::Setup setup;
        setup.scenario_key = std::move(scenario);
        setup.start_date = world.today();
        setup.player = player;
        if (founded) {
            setup.flags = sim::game::kGameFounded;
            setup.custom.surname = "Соколин";
            setup.custom.house_genitive = "Соколиных";
            if (identified) {
                setup.founder = world.dynasties().head[player.index()];
                setup.founder_father_name = core::StringId(9);
            }
        }
        REQUIRE(world.create_game(setup, sim::game::Goal::Survive));
        return world;
    };
    auto world = make_founder();
    const auto founder = world.game().setup.founder;
    const auto hash = world.compute_hash();
    const auto marriage = sim::MarriageRules::defaults();
    const auto hud = game::make_hud(world, player, {.marriage = &marriage});
    REQUIRE(hud.founder_risk.visible);
    CHECK(hud.founder_risk.member == founder.value());
    CHECK(hud.founder_risk.can_search);
    CHECK(game::solitary_founder(world) == founder);
    CHECK(world.compute_hash() == hash);

    auto restored = test::load_state(test::state_bytes(world));
    REQUIRE(restored.has_value());
    CHECK(game::solitary_founder(restored.value()) == founder);
    CHECK(game::make_hud(restored.value(), player, {.marriage = &marriage}).founder_risk.can_search);
    auto busy = marriage;
    busy.negotiation.max_parallel_negotiations = 0;
    const auto blocked = game::make_hud(world, player, {.marriage = &busy});
    CHECK(blocked.founder_risk.visible);
    CHECK_FALSE(blocked.founder_risk.can_search);
    CHECK_FALSE(game::make_hud(world, DynastyId(1)).founder_risk.visible);
    CHECK_FALSE(game::solitary_founder(make_dynasty_world(player)).valid());
    CHECK_FALSE(game::solitary_founder(make_founder("other")).valid());
    CHECK_FALSE(game::solitary_founder(make_founder("m1", false)).valid());
    CHECK_FALSE(game::solitary_founder(make_founder("m1", false, false)).valid());

    SUBCASE("a second living member ends the solitary warning") {
        sim::CharacterInit child;
        child.dynasty = player;
        child.birth_date = world.today() - 365;
        REQUIRE(world.create_character(child).valid());
        CHECK_FALSE(game::make_hud(world, player).founder_risk.visible);
    }
    SUBCASE("a spouse in another house also ends the unmarried warning") {
        sim::CharacterInit spouse;
        spouse.dynasty = DynastyId(1);
        spouse.sex = sim::Sex::Female;
        spouse.birth_date = Date::from_ymd(1672, 1, 1);
        const auto wife = world.create_character(spouse);
        REQUIRE(world.marry(founder, wife));
        CHECK_FALSE(game::make_hud(world, player).founder_risk.visible);
    }
    SUBCASE("a dead founder is never a search target") {
        REQUIRE(world.die(founder, sim::CauseOfDeath::Illness));
        CHECK_FALSE(game::make_hud(world, player).founder_risk.visible);
    }
}
