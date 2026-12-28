#include "pat/sim/court/commands.hpp"
#include "pat/sim/court/payroll.hpp"
#include "pat/sim/court/servant_market.hpp"
#include "pat/sim/court/servants.hpp"
#include "pat/sim/economy/administrator.hpp"
#include "pat/sim/economy/forecast.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/economy/modifiers.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "economy_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::economy;
using pat::core::Fixed32;
using pat::core::StringId;

constexpr auto kStart = Date::from_ymd(1703, 5, 31);
constexpr auto kJune = Date::from_ymd(1703, 6, 1);
constexpr auto kJuly = Date::from_ymd(1703, 7, 1);
constexpr DynastyId kCrown(0);
constexpr DynastyId kHouse(1);
constexpr auto kCrownAccount = AccountRef::crown();
constexpr auto kHouseAccount = AccountRef::of(kHouse);
constexpr court::OfficeTypeId kColonel = 8;
constexpr std::uint16_t kWage = 500;

struct Scene {
    World world{kStart, 390};
    std::shared_ptr<CourtRules> rules = std::make_shared<CourtRules>(CourtRules::defaults());
    CharacterId emperor;
    CharacterId holder;

    explicit Scene(bool unified = false, bool with_economy = true) {
        REQUIRE(world.enable_dynasty_mode());
        emperor = head(kCrown);
        holder = head(kHouse);
        if (with_economy) {
            REQUIRE(world.enable_economy(unified ? kCrown : DynastyId{}));
        }
    }

    CharacterId head(DynastyId dynasty) {
        REQUIRE(world.create_dynasty(StringId(1 + dynasty.value())) == dynasty);
        world.add_honor(dynasty, 300);
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = Date::from_ymd(1663, 1, 1);
        init.skills.fill(Fixed32::from_int(15));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        REQUIRE(world.set_dynasty_head(dynasty, id));
        return id;
    }

    void office(CharacterId person, std::uint32_t locus = 0) {
        REQUIRE(world
                    .add_court_office({.type = kColonel,
                                       .locus = locus,
                                       .holder = person,
                                       .appointer = kCrown,
                                       .since = kStart,
                                       .patron = {}})
                    .has_value());
    }

    court::ServantId servant(court::ServantRole role = court::ServantRole::Spy) {
        const auto id =
            world.add_court_servant({.dynasty = kHouse,
                                     .name = StringId(3),
                                     .birth_year = 1670,
                                     .hired_month = static_cast<std::uint16_t>(court_month(kStart) - 1),
                                     .role = role,
                                     .skill = 10,
                                     .loyalty = static_cast<std::uint8_t>(rules->balance.loyalty_base),
                                     .wage_kop = kWage});
        REQUIRE(id.has_value());
        return *id;
    }

    void keep_vacancies_closed() {
        for (auto& office : rules->offices) {
            office.from_date = Date::from_ymd(1704, 1, 1);
        }
    }

    Simulation simulation(std::shared_ptr<const ServantNames> names = {}) const {
        auto simulation = pat::test::economy_sim(world, pat::test::default_rules());
        install_court_systems(simulation, rules, {}, std::move(names));
        return simulation;
    }
};

Kopecks estimated_line(const TreasuryForecast& forecast, LedgerCode code) {
    const auto index = ledger_index(code);
    REQUIRE(index.has_value());
    return forecast.monthly_lines[*index];
}

Kopecks closed_line(const World& world, AccountRef account, LedgerCode code) {
    const auto row = world.resolve_account(account);
    const auto index = ledger_index(code);
    REQUIRE(row.has_value());
    REQUIRE(index.has_value());
    return world.economy().accounts.ring_lines(*row, 0)[*index];
}

void check_closed_forecast(const World& world, AccountRef account, const TreasuryForecast& forecast) {
    const auto row = world.resolve_account(account);
    REQUIRE(row.has_value());
    const auto lines = world.economy().accounts.ring_lines(*row, 0);
    REQUIRE(lines.size() == forecast.monthly_lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        CAPTURE(i);
        CHECK(lines[i] == forecast.monthly_lines[i]);
    }
    CHECK(world.treasury(account) - forecast.treasury == forecast.monthly_net);
}

std::shared_ptr<const ServantNames> market_names() {
    auto pools = std::make_shared<NamePools>();
    GivenName name;
    name.id = "test_name";
    name.name_key = "names.test_name";
    pools->given_names.push_back(std::move(name));
    return std::make_shared<const ServantNames>(ServantNames{std::move(pools), {StringId(3)}});
}

}  // namespace

TEST_CASE("court payroll: both treasury modes close salary and wages as forecast") {
    for (const bool unified : {false, true}) {
        CAPTURE(unified);
        Scene scene(unified);
        scene.office(scene.holder);
        if (unified) {
            scene.office(scene.emperor, 1);
            REQUIRE(scene.world.resolve_account(kCrownAccount) ==
                    scene.world.resolve_account(AccountRef::of(kCrown)));
        } else {
            REQUIRE(scene.world.resolve_account(kCrownAccount) !=
                    scene.world.resolve_account(AccountRef::of(kCrown)));
        }
        (void)scene.servant();

        const auto* office = scene.rules->find_office(kColonel);
        REQUIRE(office != nullptr);
        const auto salary = office->salary_kop;
        REQUIRE(salary > kWage);
        const auto court_forecast = court::court_monthly_forecast(scene.world, *scene.rules, kHouse);
        CHECK(court_forecast.salaries_in_kop == salary);
        CHECK(court_forecast.servant_wages_kop == kWage);
        const auto& breakdown = court_forecast.breakdown;
        CHECK(breakdown.root().code == 14600);
        CHECK(breakdown.root().unit == Unit::Kopecks);
        CHECK(breakdown.total() == salary - kWage);
        CHECK(breakdown.child_count(kRootNode) == 2);
        REQUIRE(breakdown.find(14601) != kNoNode);
        REQUIRE(breakdown.find(14602) != kNoNode);
        CHECK(breakdown.node(breakdown.find(14601)).value == salary);
        CHECK(breakdown.node(breakdown.find(14602)).value == -kWage);
        CHECK(breakdown.is_consistent());

        const auto& economy = pat::test::default_rules();
        const StaticPriceSource prices(economy.production);
        const auto crown =
            forecast_treasury(scene.world, economy, prices, {}, kCrownAccount, scene.rules.get());
        const auto house =
            forecast_treasury(scene.world, economy, prices, {}, kHouseAccount, scene.rules.get());
        CHECK(estimated_line(crown, LedgerCode::SalariesOut) == -salary);
        CHECK(estimated_line(crown, LedgerCode::SalariesIn) == 0);
        CHECK(estimated_line(house, LedgerCode::SalariesIn) == salary);
        CHECK(estimated_line(house, LedgerCode::CourtUpkeep) == -kWage);

        auto simulation = scene.simulation();
        (void)simulation.tick();
        REQUIRE(simulation.world().today() == kJune);
        check_closed_forecast(simulation.world(), kCrownAccount, crown);
        check_closed_forecast(simulation.world(), kHouseAccount, house);
        CHECK(simulation.world().treasury(kCrownAccount) == -salary);
        CHECK(simulation.world().treasury(kHouseAccount) == salary - kWage);
    }
}

TEST_CASE("court payroll: the salary pair saturates together and the same month cannot pay twice") {
    Scene scene;
    scene.office(scene.holder);
    const auto* office = scene.rules->find_office(kColonel);
    REQUIRE(office != nullptr);
    REQUIRE(office->salary_kop > 7);
    REQUIRE(scene.world.set_initial_treasury(kHouseAccount, kMaxTreasuryKop - 7));
    const auto close = [&] {
        return settle_month(scene.world, pat::test::default_rules(), {}, kJune, scene.rules.get());
    };
    const auto report = close();
    REQUIRE(report.closed);
    CHECK(report.refused_kop == office->salary_kop - 7);
    CHECK(closed_line(scene.world, kHouseAccount, LedgerCode::SalariesIn) == 7);
    CHECK(closed_line(scene.world, kCrownAccount, LedgerCode::SalariesOut) == -7);
    const auto hash = scene.world.compute_hash();
    CHECK_FALSE(close().closed);
    CHECK(scene.world.compute_hash() == hash);
}

TEST_CASE("court payroll: the hire fee covers the closing month only") {
    Scene scene;
    scene.keep_vacancies_closed();
    constexpr auto role = court::ServantRole::Spy;
    constexpr Kopecks funds = 10'000;
    REQUIRE(scene.world.set_initial_treasury(kHouseAccount, funds));
    REQUIRE(scene.world.set_court_market(court_month(kStart), 391));
    const auto names = market_names();
    CommandContent content;
    content.court = scene.rules.get();
    content.servant_names = names.get();
    const Command hire{kHouse, cmd::HireServant{role, 0}};
    REQUIRE(validate(scene.world, hire, content).has_value());
    apply(scene.world, hire, content);
    const auto hired = scene.world.court_servants_of(kHouse, role);
    REQUIRE(hired.size() == 1);
    const auto servant = scene.world.find_court_servant(hired.front());
    REQUIRE(servant.has_value());
    const auto fee = 2 * static_cast<Kopecks>(servant->wage_kop);
    REQUIRE(fee > 0);
    CHECK(scene.world.treasury(kHouseAccount) == funds - fee);
    // The projected rate covers the next month. Only the fee belongs to the current ledger.
    CHECK(court::court_monthly_forecast(scene.world, *scene.rules, kHouse).servant_wages_kop ==
          servant->wage_kop);

    auto simulation = scene.simulation(names);
    (void)simulation.tick();
    REQUIRE(simulation.world().today() == kJune);
    CHECK(closed_line(simulation.world(), kHouseAccount, LedgerCode::CourtUpkeep) == -fee);
    CHECK(simulation.world().treasury(kHouseAccount) == funds - fee);

    const auto& economy = pat::test::default_rules();
    const StaticPriceSource prices(economy.production);
    const auto forecast =
        forecast_treasury(simulation.world(), economy, prices, {}, kHouseAccount, scene.rules.get());
    CHECK(estimated_line(forecast, LedgerCode::CourtUpkeep) == -servant->wage_kop);
    simulation.run_days(kJuly - kJune);
    REQUIRE(simulation.world().today() == kJuly);
    check_closed_forecast(simulation.world(), kHouseAccount, forecast);
}

TEST_CASE("court payroll: a negative closing balance drives arrears and favor until funded") {
    Scene scene;
    scene.keep_vacancies_closed();
    scene.rules->balance.loyalty_pull_permille = 0;
    const auto first = scene.servant();
    const auto second = scene.servant(court::ServantRole::Guard);
    const auto base_favor = scene.world.court_favor_x100(kHouse);
    const auto& balance = scene.rules->balance;

    auto simulation = scene.simulation();
    (void)simulation.tick();
    REQUIRE(simulation.world().today() == kJune);
    CHECK(closed_line(simulation.world(), kHouseAccount, LedgerCode::CourtUpkeep) == -2 * kWage);
    CHECK(simulation.world().treasury(kHouseAccount) == -2 * kWage);
    for (const auto id : {first, second}) {
        const auto servant = simulation.world().find_court_servant(id);
        REQUIRE(servant.has_value());
        CHECK(servant->arrears == 1);
        CHECK(servant->loyalty == balance.loyalty_base - balance.arrears_loss);
    }
    (void)simulation.tick();  // apply the favor command emitted after settlement
    CHECK(simulation.world().court_favor_x100(kHouse) == base_favor - balance.arrears_favor_x100);

    World funded = simulation.world();
    REQUIRE(funded.post_money(kHouseAccount, LedgerCode::Adjustment, 4 * kWage) == 4 * kWage);
    const auto pending = simulation.pending_internal();
    simulation.restore_state(std::move(funded), std::vector<Command>(pending.begin(), pending.end()));
    simulation.run_days(kJuly - simulation.world().today());
    REQUIRE(simulation.world().today() == kJuly);
    CHECK(closed_line(simulation.world(), kHouseAccount, LedgerCode::CourtUpkeep) == -2 * kWage);
    CHECK(simulation.world().treasury(kHouseAccount) == 0);
    for (const auto id : {first, second}) {
        const auto servant = simulation.world().find_court_servant(id);
        REQUIRE(servant.has_value());
        CHECK(servant->arrears == 0);
        CHECK(servant->loyalty == balance.loyalty_base - balance.arrears_loss + balance.paid_bonus);
    }
}

TEST_CASE("court payroll: only consecutive months in arrears trigger a logged resignation") {
    Scene scene;
    scene.keep_vacancies_closed();
    const auto id = scene.servant();
    auto sim = scene.simulation();
    const Command quit{{}, cmd::FireServant{id, cmd::ServantFireReason::Quit}};
    for (int month = 1; month <= 3; ++month) {
        const auto payday = Date::from_ymd(1703, 5 + month, 1);
        while (sim.world().today() < payday)
            (void)sim.tick();
        const auto servant = sim.world().find_court_servant(id);
        REQUIRE(servant.has_value());
        CHECK(servant->arrears == month);
        CHECK(std::ranges::count(sim.pending_internal(), quit) == (month == 3 ? 1 : 0));
    }
    (void)sim.tick();
    CHECK_FALSE(sim.world().find_court_servant(id));
    CHECK(std::ranges::count(sim.pending_internal(), quit) == 0);
    CHECK(sim.world().check_invariants().empty());
}

TEST_CASE("court payroll: missing rules or economy leave money and arrears unchanged") {
    const auto& economy = pat::test::default_rules();
    const StaticPriceSource prices(economy.production);
    SUBCASE("economy without court rules") {
        Scene scene;
        scene.office(scene.holder);
        const auto servant_id = scene.servant();
        const auto forecast = forecast_treasury(scene.world, economy, prices, {}, kHouseAccount);
        CHECK(forecast.monthly_net == 0);

        auto simulation = pat::test::economy_sim(scene.world, economy);
        (void)simulation.tick();
        REQUIRE(simulation.world().today() == kJune);
        check_closed_forecast(simulation.world(), kHouseAccount, forecast);
        CHECK(closed_line(simulation.world(), kCrownAccount, LedgerCode::SalariesOut) == 0);
        const auto servant = simulation.world().find_court_servant(servant_id);
        REQUIRE(servant.has_value());
        CHECK(servant->arrears == 0);
        CHECK(servant->loyalty == scene.rules->balance.loyalty_base);
    }
    SUBCASE("court without economy") {
        Scene scene(false, false);
        scene.office(scene.holder);
        const auto servant_id = scene.servant();
        const auto forecast = court::court_monthly_forecast(scene.world, *scene.rules, kHouse);
        CHECK(forecast.salaries_in_kop == 0);
        CHECK(forecast.servant_wages_kop == 0);

        auto simulation = scene.simulation();
        (void)simulation.tick();
        REQUIRE(simulation.world().today() == kJune);
        CHECK_FALSE(simulation.world().economy_present());
        CHECK(simulation.world().treasury(kHouseAccount) == 0);
        const auto servant = simulation.world().find_court_servant(servant_id);
        REQUIRE(servant.has_value());
        CHECK(servant->arrears == 0);
        CHECK(servant->loyalty == scene.rules->balance.loyalty_base);
    }
}

TEST_CASE("court servants: betrayal is monotone, clamped and independent of the simulation") {
    const auto rules = CourtRules::defaults();
    const auto& b = rules.balance;
    const auto unit = b.betrayal_bribe_unit_kop;
    court::Servant servant;
    servant.loyalty = 50;
    CHECK(court::betrayal_permille(rules, servant, 0, 0) == b.betrayal_base_permille);
    CHECK(court::betrayal_permille(rules, servant, unit - 1, 0) == b.betrayal_base_permille);
    CHECK(court::betrayal_permille(rules, servant, unit, 0) ==
          b.betrayal_base_permille + b.betrayal_per_unit_permille);
    CHECK(court::betrayal_permille(rules, servant, -unit, 0) == b.betrayal_base_permille);
    CHECK(court::betrayal_permille(rules, servant, 0, 100) == 0);
    servant.loyalty = 20;
    CHECK(court::unreliable_servant(rules, servant));
    CHECK(court::betrayal_permille(rules, servant, 0, 0) > b.betrayal_base_permille);
    for (int l = 0; l <= 100; ++l) {
        servant.loyalty = static_cast<std::uint8_t>(l);
        CHECK(court::unreliable_servant(rules, servant) == (l < b.unreliable_below));
        const auto chance = court::betrayal_permille(rules, servant, 2 * unit, 3);
        CHECK(chance >= 0);
        CHECK(chance <= 1000);
        CHECK(court::betrayal_permille(rules, servant, 3 * unit, 3) >= chance);
        CHECK(court::betrayal_permille(rules, servant, 2 * unit, 4) <= chance);
        if (l > 0) {
            --servant.loyalty;
            CHECK(court::betrayal_permille(rules, servant, 2 * unit, 3) >= chance);
        }
    }
    auto extreme = rules;
    extreme.balance.betrayal_bribe_unit_kop = 1;
    CHECK(court::betrayal_permille(extreme, servant, std::numeric_limits<Kopecks>::max(), 0) == 1000);
}

TEST_CASE(
    "court servants: steward supports only his estate and halves both terms alongside an administrator") {
    Scene scene(false, false);
    auto& w = scene.world;
    const auto& rules = pat::test::default_rules();
    const auto* court_rules = scene.rules.get();
    const auto local = w.create_province(StringId{20}, kHouse, Fixed32::from_int(1));
    const auto other = w.create_province(StringId{21}, kCrown, Fixed32::from_int(1));
    REQUIRE(w.enable_economy());
    const auto modifiers = compute_province_modifiers(w, rules, nullptr, local);
    const auto input = [&] { return administration_input(w, nullptr, local, &modifiers, court_rules); };
    const auto without = compute_administration(rules.control, input());
    CHECK(without ==
          compute_administration(rules.control, administration_input(w, nullptr, local, &modifiers)));
    CHECK(explain_control(rules, input()).find(term::kControlSteward) == kNoNode);
    const auto spy = scene.servant(court::ServantRole::Spy);
    const auto agent = court::servant_in_role(w, kHouse, court::ServantRole::Spy);
    REQUIRE(agent.has_value());
    CHECK(agent->id == spy);
    CHECK(without == compute_administration(rules.control, input()));

    const auto id = scene.servant(court::ServantRole::Steward);
    auto steward = *w.find_court_servant(id);
    CHECK(without == compute_administration(rules.control, input()));
    steward.skill = 14;
    REQUIRE(w.update_court_servant(steward));
    CHECK(input().steward_control == Fixed32::from_int(2));
    CHECK(input().steward_corruption_permille == -20);
    const auto foreign = administration_input(w, nullptr, other, nullptr, court_rules);
    CHECK(foreign.steward_control == Fixed32::zero());
    CHECK(foreign.steward_corruption_permille == 0);
    const auto control = explain_control(rules, input());
    const auto corruption = explain_corruption(rules, input());
    REQUIRE(control.find(term::kControlSteward) != kNoNode);
    REQUIRE(corruption.find(term::kCorruptionSteward) != kNoNode);
    CHECK(control.node(control.find(term::kControlSteward)).value == 2LL * Fixed32::one_raw);
    CHECK(corruption.node(corruption.find(term::kCorruptionSteward)).value == -20);
    CHECK(control.is_consistent());
    CHECK(corruption.is_consistent());
    const auto projected = compute_administration(rules.control, input());
    CHECK(projected.control > without.control);
    CHECK(projected.corruption < without.corruption);
    // F7 must consume exactly the same staff as the preview, including on an already clean cache.
    scene.keep_vacancies_closed();
    auto sim = scene.simulation();
    (void)sim.tick();
    CHECK(sim.world().economy().provinces.control[local.index()] == projected.control);
    CHECK(sim.world().economy().provinces.corruption[local.index()] == projected.corruption);

    REQUIRE(w.set_province_administrator(local, scene.holder));
    const auto governed = administration_input(w, nullptr, local, nullptr, court_rules);
    CHECK(governed.steward_control == Fixed32::from_int(1));
    CHECK(governed.steward_corruption_permille == -10);
    steward.skill = 6;
    REQUIRE(w.update_court_servant(steward));
    const auto weak = administration_input(w, nullptr, local, nullptr, court_rules);
    CHECK(weak.steward_control == Fixed32::from_int(-1));
    CHECK(weak.steward_corruption_permille == 10);
    w.set_province_owner(local, kCrown);
    CHECK(input().steward_control == Fixed32::zero());
    w.set_province_owner(local, kHouse);
    CHECK(input().steward_corruption_permille == 20);
    REQUIRE(w.remove_court_servant(id));
    CHECK(compute_administration(rules.control, input()) == without);
}
