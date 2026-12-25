#include "pat/game/economy_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/religion/economy.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/religion/text.hpp"
#include "pat/sim/traits.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ui_loc_fixture.hpp"

namespace {

using namespace pat;
using namespace sim;
using namespace sim::economy;
using core::Fixed32;
using core::StringId;
using ui::EconomyNumber;
using ui::EconomyUnit;

/// Reads the rendered Russian number, ignoring grouping spaces and its unit suffix.
/// The result is in kopecks for money, tenths for decimals/percent, and whole people/counts.
std::int64_t shown_value(std::string text, EconomyUnit unit) {
    constexpr std::string_view kMinus = "\xE2\x88\x92";
    const auto minus = text.find(kMinus);
    if (minus != std::string::npos) {
        text.replace(minus, kMinus.size(), "-");
    }
    const bool negative = text.find('-') != std::string::npos;
    const int decimals = unit == EconomyUnit::Kopecks                                ? 2
                         : unit == EconomyUnit::People || unit == EconomyUnit::Count ? 0
                                                                                     : 1;
    const auto comma = text.find(',');
    std::int64_t whole = 0;
    std::int64_t fraction = 0;
    int fractional_digits = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c < '0' || c > '9') {
            continue;
        }
        if (comma != std::string::npos && i > comma) {
            if (fractional_digits < decimals) {
                fraction = fraction * 10 + c - '0';
                ++fractional_digits;
            }
        } else {
            whole = whole * 10 + c - '0';
        }
    }
    std::int64_t scale = 1;
    for (int i = 0; i < decimals; ++i) {
        scale *= 10;
    }
    while (fractional_digits++ < decimals) {
        fraction *= 10;
    }
    const auto result = whole * scale + fraction;
    return negative ? -result : result;
}

void check_explanation(const ui::Explanation& explanation, EconomyUnit unit) {
    REQUIRE_FALSE(explanation.value.empty());
    CHECK(explanation.label.find("[[") == std::string::npos);
    if (explanation.terms.empty()) {
        return;
    }
    std::int64_t sum = 0;
    for (const auto& term : explanation.terms) {
        check_explanation(term, unit);
        sum += shown_value(term.value, unit);
    }
    CHECK(sum == shown_value(explanation.value, unit));
}

void check_number(const EconomyNumber& value) {
    const auto& loc = test::ui_localizer();
    CHECK(value.explanation.label.find("[[") == std::string::npos);
    std::string canonical;
    switch (value.unit) {
        case EconomyUnit::Kopecks:
            canonical = pat::game::format_breakdown_value(loc, Unit::Kopecks, value.value, false);
            break;
        case EconomyUnit::People:
            canonical = pat::game::format_breakdown_value(loc, Unit::People, value.value, false);
            break;
        case EconomyUnit::Points:
            canonical = pat::game::format_breakdown_value(loc, Unit::Points, value.value, false);
            break;
        case EconomyUnit::Pieces:
            canonical = pat::game::format_breakdown_value(loc, Unit::Pieces, value.value, false);
            break;
        case EconomyUnit::Permille:
            canonical = pat::game::format_breakdown_value(loc, Unit::Permille, value.value, false);
            break;
        case EconomyUnit::Ppm:
            canonical = pat::game::format_breakdown_value(loc, Unit::Ppm, value.value, false);
            break;
        case EconomyUnit::Hundredths:
            canonical = pat::game::format_breakdown_value(loc, Unit::Hundredths, value.value, false);
            break;
        case EconomyUnit::Count:
            canonical = pat::game::format_breakdown_value(loc, Unit::Score, value.value, false);
            break;
    }
    CHECK(shown_value(value.explanation.value, value.unit) == shown_value(canonical, value.unit));
    check_explanation(value.explanation, value.unit);
}

World finance_world(DynastyId crown = DynastyId()) {
    World world(Date::from_ymd(1703, 1, 1), 17);
    (void)world.create_dynasty(StringId(1));
    (void)world.create_dynasty(StringId(2));
    REQUIRE(world.enable_economy(crown));
    return world;
}

void check_month(const ui::TreasuryMonthSnapshot& month) {
    REQUIRE(month.available);
    CHECK_FALSE(month.date.empty());
    check_number(month.opening);
    check_number(month.net);
    check_number(month.closing);
    REQUIRE(month.lines.size() == kLedgerLineCount);
    std::int64_t net = 0;
    for (std::size_t i = 0; i < month.lines.size(); ++i) {
        CHECK(month.lines[i].code == static_cast<std::uint16_t>(kLedgerCodes[i]));
        CHECK_FALSE(month.lines[i].name.empty());
        CHECK(month.lines[i].name.find("[[") == std::string::npos);
        check_number(month.lines[i].amount);
        net += month.lines[i].amount.value;
    }
    CHECK(month.net.value == net);
    CHECK(month.opening.value + net == month.closing.value);
}

void check_treasury(const ui::TreasurySnapshot& snapshot) {
    REQUIRE(snapshot.available);
    check_number(snapshot.treasury);
    check_month(snapshot.current);
    CHECK(snapshot.current.closing.value == snapshot.treasury.value);
    for (const auto& month : snapshot.history) {
        if (month.available) {
            check_month(month);
        }
    }
    check_number(snapshot.projected_monthly_net);
    std::int64_t projected_net = 0;
    REQUIRE(snapshot.projected_lines.size() == kLedgerLineCount);
    for (std::size_t i = 0; i < snapshot.projected_lines.size(); ++i) {
        CHECK(snapshot.projected_lines[i].code == static_cast<std::uint16_t>(kLedgerCodes[i]));
        check_number(snapshot.projected_lines[i].amount);
        projected_net += snapshot.projected_lines[i].amount.value;
    }
    CHECK(projected_net == snapshot.projected_monthly_net.value);
    for (const auto& balance : snapshot.projected_balances) {
        check_number(balance);
    }
}

Date next_month(Date current) {
    const auto ymd = current.ymd();
    return Date::from_ymd(ymd.year + (ymd.month == 12 ? 1 : 0), ymd.month == 12 ? 1 : ymd.month + 1, 1);
}

void advance_to(World& world, Date target) {
    while (world.today() < target) {
        (void)world.advance_day();
    }
}

class SmallCourtExpense final : public ExpenseSource {
public:
    void collect(const World&, AccountRef account, Date, std::vector<ExpenseLine>& out) const override {
        if (account == AccountRef::of(DynastyId(0))) {
            out.push_back({LedgerCode::CourtUpkeep, 10});
        }
    }
};

}  // namespace

TEST_CASE("economy snapshots: unknown entities and worlds without economy are unavailable") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    World world(Date::from_ymd(1703, 1, 1), 4);
    const auto dynasty = world.create_dynasty(StringId(1));
    const auto province = world.create_province(StringId(2), dynasty, Fixed32::one());
    CHECK_FALSE(pat::game::province_economy_snapshot(loc, world, province, rules).available);
    CHECK_FALSE(pat::game::treasury_snapshot(loc, world, AccountRef::of(dynasty), rules).available);
    REQUIRE(world.enable_economy());
    const auto before = world.compute_hash();
    CHECK_FALSE(pat::game::province_economy_snapshot(loc, world, ProvinceId(900), rules).available);
    CHECK_FALSE(pat::game::treasury_snapshot(loc, world, AccountRef::of(DynastyId(900)), rules).available);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: province state and its current-rate projection remain distinct") {
    const auto& loc = test::ui_localizer();
    auto rules = EconomyRules::defaults();
    rules.tax.head_tax_kop_year.fill(0);
    rules.production.base_price_kop.fill(0);
    World world = finance_world();
    REQUIRE(world.enable_dynasty_mode());
    const auto province = world.create_province(StringId(3), DynastyId(0), Fixed32::zero());
    CHECK(world.set_group_size(province, Group::Peasants, 1000) == 1000);
    CHECK(world.set_group_size(province, Group::Townsfolk, 300) == 300);
    world.set_province_development(province, 3);
    auto columns = world.economy_columns_mut();
    columns.slots_total[0] = 3;
    columns.control[0] = Fixed32::from_int(83);
    columns.corruption[0] = Fixed32::from_ratio(1, 4);
    columns.unrest[0] = Fixed32::from_int(44);
    columns.grain_stock[0] = Fixed32::from_ratio(11, 4);
    columns.income_last_month[0] = 12'345;
    columns.mood[index_of(Group::Peasants)] = Fixed32::from_int(-60);
    columns.wealth[index_of(Group::Peasants)] = Fixed32::from_int(71);
    REQUIRE(world.set_slot_building(province, 0, 1));
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1680, 1, 1);
    const auto administrator = world.create_character(init);
    REQUIRE(world.set_province_administrator(province, administrator));
    pat::game::EconomyViewOptions options;
    options.province_name = [](ProvinceId) { return "Имение из контента"; };
    options.dynasty_name = [](DynastyId) { return "Тестовый владелец"; };
    options.character_name = [](CharacterId) { return "Назначенный управитель"; };
    const auto before = world.compute_hash();
    const auto snapshot = pat::game::province_economy_snapshot(loc, world, province, rules, options);
    REQUIRE(snapshot.available);
    CHECK(snapshot.id == province.value());
    CHECK(snapshot.name == "Имение из контента");
    CHECK(snapshot.owner == "Тестовый владелец");
    REQUIRE(snapshot.has_administrator);
    CHECK(snapshot.administrator_id == administrator.value());
    CHECK(snapshot.administrator == "Назначенный управитель");
    CHECK(snapshot.population.value == 1300);
    CHECK(snapshot.control.value == Fixed32::from_int(83).raw());
    CHECK(snapshot.corruption.unit == EconomyUnit::Permille);
    CHECK(snapshot.corruption.value == 250);
    CHECK(snapshot.unrest.value == Fixed32::from_int(44).raw());
    CHECK(snapshot.grain.value == Fixed32::from_ratio(11, 4).raw());
    CHECK(snapshot.slots.value == 3);
    CHECK(snapshot.empty_slots.value == 2);
    CHECK(snapshot.income_last_month.value == 12'345);
    CHECK(snapshot.projected_income.value == 0);
    CHECK(snapshot.projected_control.value != snapshot.control.value);
    REQUIRE(snapshot.groups.size() == kGroupCount);
    std::int64_t people = 0;
    bool saw_peasants = false;
    for (const auto& group : snapshot.groups) {
        people += group.population.value;
        check_number(group.population);
        check_number(group.mood);
        check_number(group.wealth);
        check_number(group.projected_mood);
        if (group.key == "peasants") {
            saw_peasants = true;
            CHECK(group.population.value == 1000);
            CHECK(group.mood.value == Fixed32::from_int(-60).raw());
            CHECK(group.projected_mood.value != group.mood.value);
            CHECK(group.wealth.value == Fixed32::from_int(71).raw());
        }
    }
    CHECK(saw_peasants);
    CHECK(people == snapshot.population.value);
    REQUIRE(snapshot.buildings.size() == 1);
    const std::array<const EconomyNumber*, 13> numbers{&snapshot.population,
                                                       &snapshot.control,
                                                       &snapshot.corruption,
                                                       &snapshot.unrest,
                                                       &snapshot.grain,
                                                       &snapshot.slots,
                                                       &snapshot.empty_slots,
                                                       &snapshot.income_last_month,
                                                       &snapshot.projected_control,
                                                       &snapshot.projected_corruption,
                                                       &snapshot.projected_unrest,
                                                       &snapshot.projected_income,
                                                       &snapshot.buildings.at(0).upkeep};
    CHECK(snapshot.buildings[0].slot == 0);
    CHECK(snapshot.buildings[0].key == "building.mill");
    CHECK(snapshot.buildings[0].name == loc.format("building.mill"));
    for (const auto* number : numbers) {
        check_number(*number);
    }
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: treasury reconciles signed cents and twelve recorded months") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    World world = finance_world();
    const auto account = AccountRef::of(DynastyId(0));
    REQUIRE(world.set_initial_treasury(account, -500));
    for (int month = 0; month < 14; ++month) {
        REQUIRE(world.post_money(account, LedgerCode::GrantsIn, 125 + month) == 125 + month);
        REQUIRE(world.post_money(account, LedgerCode::CourtUpkeep, -200) == -200);
        const auto target = next_month(world.today());
        advance_to(world, target);
        REQUIRE(world.close_ledger_month(target));
    }
    REQUIRE(world.post_money(account, LedgerCode::GrantsIn, 1234) == 1234);
    REQUIRE(world.post_money(account, LedgerCode::CourtUpkeep, -2345) == -2345);
    pat::game::EconomyViewOptions options;
    options.dynasty_name = [](DynastyId) { return "Казна из контента"; };
    const auto before = world.compute_hash();
    const auto snapshot = pat::game::treasury_snapshot(loc, world, account, rules, options);
    REQUIRE(snapshot.available);
    CHECK(snapshot.owner == "Казна из контента");
    CHECK(snapshot.current.net.value == -1111);
    CHECK(snapshot.treasury.value == world.treasury(account));
    CHECK(snapshot.treasury.value < 0);
    const auto row = *world.resolve_account(account);
    for (std::size_t month = 0; month < snapshot.history.size(); ++month) {
        REQUIRE(snapshot.history[month].available);
        CHECK(snapshot.history[month].opening.value == world.economy().accounts.ring_opening(row, month));
        CHECK(snapshot.history[month].closing.value ==
              world.economy().accounts.ring_opening(row, month) +
                  AccountTable::sum(world.economy().accounts.ring_lines(row, month)));
        if (month > 0) {
            CHECK(snapshot.history[month - 1].opening.value == snapshot.history[month].closing.value);
        }
    }
    check_treasury(snapshot);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: forecast keeps fractional loan carry and the core forecast balances") {
    const auto& loc = test::ui_localizer();
    auto rules = EconomyRules::defaults();
    rules.loans.rate_ppm_year = 100'001;
    World world = finance_world();
    const auto account = AccountRef::of(DynastyId(0));
    REQUIRE(world.set_initial_treasury(account, 20'000));
    REQUIRE(world.set_initial_treasury(AccountRef::crown(), 100'000));
    REQUIRE(world.take_loan(DynastyId(0), 1279, rules.loans).has_value());
    StaticPriceSource prices(rules.production);
    const auto expected = forecast_treasury(world, rules, prices, {}, account);
    const auto before = world.compute_hash();
    const auto snapshot = pat::game::treasury_snapshot(loc, world, account, rules);
    check_treasury(snapshot);
    CHECK(snapshot.projected_monthly_net.value == -10);
    CHECK(snapshot.projected_balances[0].value == world.treasury(account) - 10);
    CHECK(snapshot.projected_balances[1].value == world.treasury(account) - 21);
    CHECK(snapshot.projected_balances.back().value == world.treasury(account) - 127);
    for (std::size_t i = 0; i < snapshot.projected_balances.size(); ++i) {
        CHECK(snapshot.projected_balances[i].value == expected.balance[i]);
    }
    CHECK(snapshot.projected_monthly_net.value == expected.monthly_net);
    for (std::size_t i = 0; i < snapshot.projected_lines.size(); ++i) {
        CHECK(snapshot.projected_lines[i].amount.value == expected.monthly_lines[i]);
    }
    const auto crown = pat::game::treasury_snapshot(loc, world, AccountRef::crown(), rules);
    check_treasury(crown);
    CHECK(crown.projected_monthly_net.value == 10);
    CHECK(crown.projected_balances.back().value == world.treasury(AccountRef::crown()) + 127);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: one treasury resolves the same account without changing state") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    World world = finance_world(DynastyId(0));
    REQUIRE(world.set_initial_treasury(AccountRef::crown(), 12345));
    REQUIRE(world.post_money(AccountRef::crown(), LedgerCode::GrantsIn, -5) == -5);
    const auto before = world.compute_hash();
    const auto crown = pat::game::treasury_snapshot(loc, world, AccountRef::crown(), rules);
    const auto holder = pat::game::treasury_snapshot(loc, world, AccountRef::of(DynastyId(0)), rules);
    check_treasury(crown);
    check_treasury(holder);
    CHECK(crown.treasury.value == 12340);
    CHECK(holder.treasury.value == crown.treasury.value);
    CHECK(holder.current.net.value == crown.current.net.value);
    for (const auto& month : crown.history) {
        CHECK_FALSE(month.available);
    }
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: projected balance clamps keep an additive explanation") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    World world = finance_world();
    const auto account = AccountRef::of(DynastyId(0));
    REQUIRE(world.set_initial_treasury(account, -kMaxTreasuryKop + 5));
    const ExpenseSources expenses{std::make_shared<SmallCourtExpense>()};
    pat::game::EconomyViewOptions options;
    options.expenses = &expenses;
    const auto before = world.compute_hash();
    const auto snapshot = pat::game::treasury_snapshot(loc, world, account, rules, options);
    check_treasury(snapshot);
    CHECK(snapshot.projected_monthly_net.value == -10);
    for (const auto& balance : snapshot.projected_balances) {
        CHECK(balance.value == -kMaxTreasuryKop);
    }
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: recorded signed cents and fractional projections have exact displayed sums") {
    const auto& loc = test::ui_localizer();
    const auto money = pat::game::recorded_economy_value(loc, EconomyUnit::Kopecks, -5, "economy.tax.total");
    CHECK(money.value == -5);
    CHECK(money.explanation.value == "\xE2\x88\x92"
                                     "0,05 \xE2\x82\xBD");
    check_number(money);
    struct FractionCase {
        Unit unit;
        EconomyUnit display_unit;
        std::int64_t part;
    };
    const std::array cases{FractionCase{Unit::Points, EconomyUnit::Points, Fixed32::from_ratio(1, 25).raw()},
                           FractionCase{Unit::Pieces, EconomyUnit::Pieces, Fixed32::from_ratio(1, 25).raw()},
                           FractionCase{Unit::Ppm, EconomyUnit::Ppm, 400}};
    for (const auto& sample : cases) {
        Breakdown fractional;
        fractional.begin(term::kControlTarget, sample.unit, sample.part * 2);
        fractional.add_term(kRootNode, term::kControlBase, sample.part);
        fractional.add_term(kRootNode, term::kControlAdministrator, sample.part);
        REQUIRE(fractional.is_consistent());
        const auto value = pat::game::projected_economy_value(loc, fractional, "economy.control.target");
        CHECK(value.value == fractional.node(kRootNode).value);
        CHECK(value.unit == sample.display_unit);
        CHECK(shown_value(value.explanation.value, sample.display_unit) == 1);
        REQUIRE(value.explanation.terms.size() == 3);
        CHECK(value.explanation.terms.back().label == loc.format("ui.explain.rounding"));
        CHECK(shown_value(value.explanation.terms.back().value, sample.display_unit) == 1);
        check_number(value);
    }
}

TEST_CASE("economy snapshots: treasurer reaches treasury forecasts and additive province explanations") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    const StaticPriceSource prices(rules.production);
    for (const bool united : {false, true}) {
        World world = finance_world(united ? DynastyId(0) : DynastyId{});
        REQUIRE(world.enable_dynasty_mode());
        CharacterInit init;
        init.dynasty = DynastyId(0);
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const auto holder = world.create_character(init);
        REQUIRE(holder.valid());
        REQUIRE(world.set_dynasty_head(DynastyId(0), holder));
        court::Office office;
        office.type = 11;
        office.holder = holder;
        office.since = world.today();
        REQUIRE(world.add_court_office(office).has_value());
        const auto province = world.create_province(StringId(3), DynastyId(0), Fixed32::zero());
        REQUIRE(world.set_group_size(province, Group::Townsfolk, 1000) == 1000);
        auto columns = world.economy_columns_mut();
        columns.kind[0] = static_cast<std::uint8_t>(ProvinceKind::City);
        columns.control[0] = Fixed32::from_int(100);
        columns.wealth[index_of(Group::Townsfolk)] = Fixed32::from_int(100);
        columns.capacity[0] = Fixed32::from_int(100);
        columns.slots_total[0] = 1;
        REQUIRE(world.set_slot_building(province, 0, 1));
        CourtRules court_rules = CourtRules::defaults();
        for (const std::int32_t shift : {-137, 137}) {
            for (auto& def : court_rules.offices) {
                if (def.slot == 11) {
                    def.crown_income_permille = shift;
                    def.crown_expense_permille = -shift;
                }
            }
            pat::game::EconomyViewOptions options;
            options.court_rules = &court_rules;
            for (const auto kind : {OwnerKind::Crown, OwnerKind::Dynasty}) {
                if (kind == OwnerKind::Dynasty) {
                    world.set_province_owner(province, DynastyId(0));
                } else {
                    REQUIRE(world.set_province_owner_kind(province, kind));
                }
                const auto before = world.compute_hash();
                const auto base = pat::game::province_economy_snapshot(loc, world, province, rules);
                const auto snapshot =
                    pat::game::province_economy_snapshot(loc, world, province, rules, options);
                const auto modifiers = compute_province_modifiers(world, rules, nullptr, province);
                const auto production =
                    compute_province_production(rules, production_input(world, prices, province, &modifiers));
                const auto expected = compute_province_income(
                    rules, tax_input(world, rules, province), production.holding_income_kop, shift);
                CHECK(snapshot.projected_income.value == expected.owner_total());
                check_number(snapshot.projected_income);
                if (kind == OwnerKind::Crown) {
                    REQUIRE(snapshot.projected_income.value != base.projected_income.value);
                    const auto& bonus = snapshot.projected_income.explanation.terms.back();
                    CHECK(bonus.label == loc.format("office.treasurer.name"));
                    CHECK(shown_value(bonus.value, EconomyUnit::Kopecks) ==
                          snapshot.projected_income.value - base.projected_income.value);
                } else {
                    CHECK(snapshot.projected_income.value == base.projected_income.value);
                }
                const auto treasury =
                    pat::game::treasury_snapshot(loc, world, AccountRef::crown(), rules, options);
                const auto forecast =
                    forecast_treasury(world, rules, prices, {}, AccountRef::crown(), &court_rules);
                const auto unmodified = forecast_treasury(world, rules, prices, {}, AccountRef::crown());
                CHECK(treasury.projected_monthly_net.value == forecast.monthly_net);
                CHECK(forecast.monthly_net != unmodified.monthly_net);
                for (std::size_t i = 0; i < treasury.projected_lines.size(); ++i) {
                    CHECK(treasury.projected_lines[i].amount.value == forecast.monthly_lines[i]);
                }
                check_treasury(treasury);
                CHECK(world.compute_hash() == before);
            }
            REQUIRE(world.set_province_owner_kind(province, OwnerKind::Crown));
            world.economy_columns_mut().control[0] = Fixed32{};
            const auto anarchy = pat::game::province_economy_snapshot(loc, world, province, rules, options);
            CHECK(anarchy.projected_income.value == 0);
            check_number(anarchy.projected_income);
            world.economy_columns_mut().control[0] = Fixed32::from_int(100);
        }
    }
}

TEST_CASE("economy snapshots: court administrator content respects explicit profile overrides") {
    const auto& loc = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    World world = finance_world();
    REQUIRE(world.enable_dynasty_mode());
    const auto province = world.create_province(StringId(3), DynastyId(0), Fixed32::zero());
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto holder = world.create_character(init);
    REQUIRE(holder.valid());
    world.set_character_skill(holder, Skill::Stewardship, Fixed32::from_int(10));
    world.set_character_piety(holder, Fixed32::from_int(50));
    REQUIRE(world.set_character_traits(holder, std::array<std::uint16_t, 1>{42}));
    REQUIRE(world.set_province_administrator(province, holder));
    TraitCatalog traits;
    TraitDef trait;
    trait.id = 42;
    trait.skill_modifiers[static_cast<std::size_t>(Skill::Stewardship)] = Fixed32::from_int(2);
    trait.attribute_modifiers[static_cast<std::size_t>(CharacterAttribute::Piety)] = Fixed32::from_int(20);
    traits.definitions.push_back(trait);
    CourtRules court_rules = CourtRules::defaults();
    court_rules.administrator_traits = {{42, 3, 10}};
    pat::game::EconomyViewOptions options;
    options.traits = &traits;
    const auto before = world.compute_hash();
    const auto base = pat::game::province_economy_snapshot(loc, world, province, rules, options);
    options.court_rules = &court_rules;
    const auto snapshot = pat::game::province_economy_snapshot(loc, world, province, rules, options);
    auto expected = administration_input(world, nullptr, province);
    expected.profile = {63, 64};
    CHECK(snapshot.projected_control.value == compute_control_target(rules.control, expected).raw());
    CHECK(snapshot.projected_corruption.value ==
          corruption_permille(compute_corruption_target(rules.control, expected)));
    CHECK(snapshot.projected_control.value != base.projected_control.value);
    check_number(snapshot.projected_control);
    check_number(snapshot.projected_corruption);
    const StubAdministratorSource override_source;
    options.administrators = &override_source;
    const auto overridden = pat::game::province_economy_snapshot(loc, world, province, rules, options);
    CHECK(overridden.projected_control.value == base.projected_control.value);
    CHECK(overridden.projected_corruption.value == base.projected_corruption.value);
    CHECK(world.compute_hash() == before);
}

TEST_CASE("economy snapshots: dynasty scores use the whole count presentation") {
    const auto& loc = test::ui_localizer();
    Breakdown score;
    score.begin(sim::game::term::kScore, Unit::Score, 12000);
    score.add_term(kRootNode, sim::game::term::kWealth, 12500);
    score.add_term(kRootNode, sim::game::term::kFaith, -500);
    const auto projected = pat::game::projected_economy_value(loc, score, "game.score.total");
    CHECK(projected.unit == EconomyUnit::Count);
    CHECK(projected.value == 12000);
    check_number(projected);
    CHECK(projected.explanation.terms.size() == 2);

    score.add_term(kRootNode, sim::game::term::kBonuses, 1);
    const auto partial = pat::game::projected_economy_value(loc, score, "game.score.total");
    CHECK(partial.unit == EconomyUnit::Count);
    CHECK(partial.explanation.value == projected.explanation.value);
    CHECK_FALSE(partial.explanation.footer.empty());
}

TEST_CASE("economy snapshots: religious mood and tax explain the shared provincial faith effects") {
    const auto& loc = test::ui_localizer();
    auto rules = EconomyRules::defaults();
    const auto peasants = index_of(Group::Peasants);
    rules.tax.head_tax_kop_year.fill(0);
    rules.tax.head_tax_kop_year[peasants] = 1200;
    for (auto& level : rules.tax.levels)
        level.tax_permille = 1000;
    rules.tax.law_permille = 1000;
    rules.production.base_price_kop.fill(0);

    const DynastyId house(0);
    auto world = finance_world();
    REQUIRE(world.enable_dynasty_mode());
    CharacterInit init;
    init.dynasty = house;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const auto head = world.create_character(init);
    REQUIRE(world.set_dynasty_head(house, head));
    const auto province = world.create_province(StringId(3), house, Fixed32::from_int(100));
    REQUIRE(province.valid());
    REQUIRE(world.set_group_size(province, Group::Peasants, 1000) == 1000);
    auto columns = world.economy_columns_mut();
    columns.control[province.index()] = Fixed32::from_int(100);
    columns.corruption[province.index()] = Fixed32::zero();
    columns.wealth[province.index() * kGroupCount + peasants] = Fixed32::from_int(100);

    namespace religion = pat::sim::religion;
    const auto faith_rules =
        std::make_shared<const religion::ReligionRules>(religion::ReligionRules::defaults());
    REQUIRE(world.enable_religion(*faith_rules));
    auto church = world.religion().church;
    church.policy = religion::ChurchPolicy::Persecution;
    REQUIRE(world.set_church_state(church));
    const auto orthodox = world.religion().meta.official_faith;
    const auto old_believers = faith_rules->stance_costs[0].faith;
    religion::ProvinceFaithRow shares;
    shares.province = province;
    shares.faith = {orthodox, old_believers, religion::kEmptyFaith, religion::kEmptyFaith};
    shares.share_pm = {600, 400};
    REQUIRE(world.set_province_faith(shares));

    const auto legacy = pat::game::province_economy_snapshot(loc, world, province, rules);
    REQUIRE(legacy.available);
    CHECK(legacy.projected_income.value == 100'000);
    world.set_economy_hooks({.religion = religion::make_religion_effect_source(faith_rules)});
    const auto hash = world.compute_hash();
    const auto projected = pat::game::province_economy_snapshot(loc, world, province, rules);
    CHECK(projected.projected_income.value == 140'000);
    REQUIRE(projected.groups.size() == kGroupCount);

    const auto find_term = [](const ui::Explanation& parent, std::string_view label) {
        return std::ranges::find(parent.terms, label, &ui::Explanation::label);
    };
    const auto mood_label = loc.format(term_key(term::kMoodReligion));
    const auto tax_label = loc.format(term_key(term::kTaxFaith));
    const auto& old_mood = legacy.groups[peasants].projected_mood.explanation;
    CHECK(find_term(old_mood, mood_label) == old_mood.terms.end());
    const auto& mood = projected.groups[peasants].projected_mood.explanation;
    const auto mood_faith = find_term(mood, mood_label);
    REQUIRE(mood_faith != mood.terms.end());
    CHECK(shown_value(mood_faith->value, EconomyUnit::Points) == -64);
    REQUIRE(mood_faith->terms.size() == 1);
    const auto& conflict = mood_faith->terms.front();
    CHECK(conflict.label == loc.format(religion::text_key(religion::kBreakdownTexts, 21200)));
    CHECK(conflict.note == loc.format("ui.province.mood_religion_conflict"));
    CHECK(shown_value(conflict.value, EconomyUnit::Points) == 64);
    check_explanation(conflict, EconomyUnit::Points);

    const auto& income = projected.projected_income.explanation;
    const auto peasant_tax = find_term(income, loc.format("economy.unrest.peasants"));
    REQUIRE(peasant_tax != income.terms.end());
    const auto tax_faith = find_term(*peasant_tax, tax_label);
    REQUIRE(tax_faith != peasant_tax->terms.end());
    CHECK(shown_value(tax_faith->value, EconomyUnit::Kopecks) == 40'000);
    REQUIRE(tax_faith->terms.size() == 1);
    const auto& multiplier = tax_faith->terms.front();
    CHECK(multiplier.label == loc.format(religion::text_key(religion::kBreakdownTexts, 21300)));
    CHECK(multiplier.note == loc.format("ui.province.tax_faith_factor"));
    CHECK(multiplier.value == pat::game::format_factor(loc, 1400));
    REQUIRE_FALSE(multiplier.terms.empty());
    CHECK(world.compute_hash() == hash);

    church.policy = religion::ChurchPolicy::Tolerance;
    REQUIRE(world.set_church_state(church));
    auto owner_faith = world.dynasty_faith(house);
    owner_faith.stance = religion::FaithStance::Schism;
    owner_faith.faith = old_believers;
    owner_faith.favor_x100 = 0;
    REQUIRE(world.set_dynasty_faith(owner_faith));
    shares.faith = {old_believers, religion::kEmptyFaith, religion::kEmptyFaith, religion::kEmptyFaith};
    shares.share_pm = {1000};
    REQUIRE(world.set_province_faith(shares));
    const auto tolerant = pat::game::province_economy_snapshot(loc, world, province, rules);
    CHECK(tolerant.projected_income.value == legacy.projected_income.value);
    const auto& tolerant_mood = tolerant.groups[peasants].projected_mood.explanation;
    const auto tolerant_faith = find_term(tolerant_mood, mood_label);
    REQUIRE(tolerant_faith != tolerant_mood.terms.end());
    CHECK(shown_value(tolerant_faith->value, EconomyUnit::Points) == 50);
    REQUIRE(tolerant_faith->terms.size() == 1);
    CHECK(shown_value(tolerant_faith->terms.front().value, EconomyUnit::Points) == -50);
}
TEST_CASE("economy snapshots: court payroll projects salary and upkeep on their localized ledger lines") {
    const auto& russian = test::ui_localizer();
    const auto rules = EconomyRules::defaults();
    const auto court_rules = CourtRules::defaults();
    constexpr DynastyId crown_house(0);
    constexpr DynastyId paid_house(1);
    auto world = finance_world(crown_house);
    REQUIRE(world.enable_dynasty_mode());

    CharacterInit init;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    init.dynasty = crown_house;
    const auto crown_head = world.create_character(init);
    REQUIRE(crown_head.valid());
    REQUIRE(world.set_dynasty_head(crown_house, crown_head));
    init.dynasty = paid_house;
    const auto holder = world.create_character(init);
    REQUIRE(holder.valid());
    REQUIRE(world.set_dynasty_head(paid_house, holder));
    world.add_honor(paid_house, 100);
    REQUIRE(world.set_initial_treasury(AccountRef::crown(), 100'000));

    constexpr court::OfficeTypeId bedchamberman = 1;
    const auto* office = court_rules.find_office(bedchamberman);
    REQUIRE(office != nullptr);
    REQUIRE(office->salary_kop == 600);
    REQUIRE(world
                .add_court_office({.type = bedchamberman,
                                   .holder = holder,
                                   .appointer = {},
                                   .since = world.today(),
                                   .patron = {}})
                .has_value());
    constexpr std::uint16_t wage = 375;
    REQUIRE(world
                .add_court_servant({.dynasty = crown_house,
                                    .name = {},
                                    .birth_year = 1670,
                                    .hired_month = static_cast<std::uint16_t>(court_month(world.today()) - 1),
                                    .role = court::ServantRole::Steward,
                                    .skill = 8,
                                    .loyalty = 50,
                                    .wage_kop = wage})
                .has_value());

    const data::DirectorySource base(PATRIARCH_DATA_DIR);
    const data::DirectorySource teaser(PATRIARCH_SOURCE_DIR "/apps/spike/teaser-data");
    const data::ContentSource* roots[] = {&base, &teaser};
    loc::LoadOptions language;
    language.chain = {"en", "ru"};
    const auto english = loc::load_localization(roots, language);
    REQUIRE(english.ok());
    for (const auto key :
         {"ui.treasury.line.code12", "ui.treasury.line.code103", "ui.treasury.line.code104"}) {
        CHECK(english.localizer.contains("en", key));
    }

    pat::game::EconomyViewOptions options;
    options.court_rules = &court_rules;
    const auto hash = world.compute_hash();
    const auto project = [&](const loc::Localizer& strings, AccountRef account) {
        return pat::game::treasury_snapshot(strings, world, account, rules, options);
    };
    const auto crown = project(russian, AccountRef::crown());
    const auto paid = project(russian, AccountRef::of(paid_house));
    check_treasury(crown);
    check_treasury(paid);
    const auto line_for = [](const ui::TreasurySnapshot& snapshot, LedgerCode code) -> const auto& {
        const auto row = std::ranges::find_if(snapshot.projected_lines, [code](const auto& candidate) {
            return candidate.code == static_cast<std::uint16_t>(code);
        });
        REQUIRE(row != snapshot.projected_lines.end());
        return *row;
    };
    const auto& salary_in = line_for(paid, LedgerCode::SalariesIn);
    const auto& upkeep = line_for(crown, LedgerCode::CourtUpkeep);
    const auto& salary_out = line_for(crown, LedgerCode::SalariesOut);
    CHECK(salary_in.name == "Жалованье");
    CHECK(salary_in.amount.value == office->salary_kop);
    CHECK(upkeep.name == "Содержание двора");
    CHECK(upkeep.amount.value == -wage);
    CHECK(salary_out.name == "Выплаты жалованья");
    CHECK(salary_out.amount.value == -salary_in.amount.value);
    CHECK(crown.projected_monthly_net.value == upkeep.amount.value + salary_out.amount.value);
    CHECK(paid.projected_monthly_net.value == salary_in.amount.value);
    CHECK(crown.current.net.value == 0);
    CHECK(paid.current.net.value == 0);

    const auto english_crown = project(english.localizer, AccountRef::crown());
    const auto english_paid = project(english.localizer, AccountRef::of(paid_house));
    CHECK(line_for(english_paid, LedgerCode::SalariesIn).name == "Salary income");
    CHECK(line_for(english_crown, LedgerCode::CourtUpkeep).name == "Court upkeep");
    CHECK(line_for(english_crown, LedgerCode::SalariesOut).name == "Salary payments");
    CHECK(world.compute_hash() == hash);
}