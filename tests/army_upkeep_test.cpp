#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/economy/ledger.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "army_route_fixture.hpp"
#include "economy_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

using pat::test::army::MovementFixture;
constexpr auto kHouse = economy::AccountRef::of(DynastyId(0));
constexpr auto kCrown = economy::AccountRef::crown();

void no_population(World& world) {
    for (std::uint32_t p = 0; p < world.provinces().size(); ++p)
        for (std::size_t g = 0; g < economy::kGroupCount; ++g)
            REQUIRE(world.set_group_size(ProvinceId(p), static_cast<economy::Group>(g), 0) == 0);
}

Simulation payroll_sim(World world, SimulationConfig config = {}) {
    if (!config.army_rules)
        config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    const economy::ExpenseSources sources{make_army_expense_source(config.army_rules)};
    Simulation simulation(std::move(world), std::move(config));
    economy::install_economy_systems(simulation, pat::test::frozen_admin_rules(), nullptr, sources);
    install_army_ledger_systems(simulation);
    return simulation;
}

void run_to(Simulation& simulation, Date date) {
    simulation.run_days(date - simulation.world().today());
    REQUIRE(simulation.world().today() == date);
}

economy::Kopecks closed_upkeep(const World& world, economy::AccountRef account) {
    const auto row = world.resolve_account(account);
    REQUIRE(row);
    const auto line = economy::ledger_index(economy::LedgerCode::ArmyUpkeep);
    REQUIRE(line);
    return world.economy().accounts.ring_lines(*row, 0)[*line];
}

void fund(Simulation& simulation, economy::Kopecks amount) {
    World world = simulation.world();
    REQUIRE(world.post_money(kHouse, economy::LedgerCode::Adjustment, amount) == amount);
    const auto pending = simulation.pending_internal();
    simulation.restore_state(std::move(world), std::vector<Command>(pending.begin(), pending.end()));
}

bool unreliable_denial(const MovementFixture& fixture, const World& world) {
    const auto denials = check_move(world,
                                    *fixture.config.army_rules,
                                    fixture.config.army_routes.get(),
                                    DynastyId(0),
                                    {fixture.id, ProvinceId(1)});
    return std::ranges::any_of(denials,
                               [](const Denial& denial) { return denial.code == ArmyDenial::Unreliable; });
}

}  // namespace

TEST_CASE("army payroll: settlement charges logical dynasty and crown expenses exactly once") {
    for (const bool shared : {false, true}) {
        INFO("shared treasury: " << shared);
        World world(Date::from_ymd(1703, 7, 31), 656);
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t d = 0; d < 2; ++d)
            REQUIRE(world.create_dynasty(pat::core::StringId(10 + d)) == DynastyId(d));
        for (std::uint32_t p = 0; p < 2; ++p)
            REQUIRE(world.create_province(pat::core::StringId(100 + p),
                                          DynastyId(0),
                                          pat::core::Fixed32::from_int(100)) == ProvinceId(p));
        REQUIRE(world.enable_economy(shared ? DynastyId(0) : DynastyId{}));
        REQUIRE(world.enable_army(ProvinceId(0)));
        no_population(world);
        REQUIRE(world.set_province_owner_kind(ProvinceId(1), economy::OwnerKind::Crown));

        Army row;
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = DynastyId(0);
        row.tag = ArmyTag::Regular;
        row.pos_kind = PosKind::InProvince;
        row.province = row.home = ProvinceId(0);
        row.comp = {1800, 200, 0, 0};
        row.quality = 55;
        row.morale_x100 = 8000;
        row.supply_x100 = 9000;
        row.raised_on = world.today();
        REQUIRE(world.create_army(row));
        row.owner = DynastyId(1);  // A visitor charges its own logical account.
        REQUIRE(world.create_army(row));
        row.owner_kind = OwnerKind::Crown;
        row.owner = {};
        row.tag = ArmyTag::Guard;
        row.comp = {1000, 0, 0, 0};
        row.quality = 0;
        REQUIRE(world.create_army(row));
        row.owner_kind = OwnerKind::Rebels;
        row.tag = ArmyTag::Insurgents;
        REQUIRE(world.create_army(row));
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = DynastyId(0);
        row.tag = ArmyTag::Levy;
        row.levy_until = world.today() + 90;
        REQUIRE(world.create_army(row));
        for (std::uint32_t p = 0; p < 2; ++p) {
            Fortress fortress;
            fortress.province = ProvinceId(p);
            fortress.level = static_cast<std::uint8_t>(2 + p);
            fortress.holder = FortHolder::Owner;
            fortress.garrison = fortress.garrison_max = 400;
            fortress.stores_days = 90;
            REQUIRE(world.set_fortress(fortress));
        }

        auto simulation = payroll_sim(std::move(world));
        simulation.tick();
        const auto& result = simulation.world();
        REQUIRE(result.today() == Date::from_ymd(1703, 8, 1));
        CHECK(static_cast<std::uint16_t>(economy::LedgerCode::ArmyUpkeep) == 105);
        CHECK_FALSE(economy::is_transfer_code(economy::LedgerCode::ArmyUpkeep));
        const economy::Kopecks house_bill = 104850 + 15000;
        const economy::Kopecks crown_bill = 40000 + 30000;
        CHECK(closed_upkeep(result, kHouse) == -(house_bill + (shared ? crown_bill : 0)));
        CHECK(closed_upkeep(result, kCrown) == -(shared ? house_bill + crown_bill : crown_bill));
        CHECK(closed_upkeep(result, economy::AccountRef::of(DynastyId(1))) == -104850);
        for (std::size_t a = 0; a < result.economy().accounts.size(); ++a) {
            const auto& accounts = result.economy().accounts;
            const auto lines = accounts.ring_lines(a, 0);
            CHECK(economy::AccountTable::sum(lines) ==
                  lines[*economy::ledger_index(economy::LedgerCode::ArmyUpkeep)]);
            CHECK(accounts.treasury(a) == economy::AccountTable::sum(lines));
        }
        if (shared) {
            CHECK(result.resolve_account(kHouse) == result.resolve_account(kCrown));
            CHECK(result.economy().accounts.treasury(0) == 0);
        }
    }
}

TEST_CASE("army payroll: three negative closings refuse orders until paid and morale reaches forty") {
    int initial_morale = 7500;
    SUBCASE("morale below forty must recover over two paid months") {}
    SUBCASE("third unpaid month is unreliable even above forty morale") {
        initial_morale = 10000;
    }
    MovementFixture fixture;
    no_population(fixture.world);
    auto unit = *fixture.world.find_army(fixture.id);
    unit.comp = {1800, 200, 0, 0};
    unit.morale_x100 = initial_morale;
    REQUIRE(fixture.world.update_army(unit));
    auto simulation = payroll_sim(fixture.world, fixture.config);
    for (int month = 8; month <= 10; ++month) {
        run_to(simulation, Date::from_ymd(1703, month, 2));
        const auto* current = simulation.world().find_army(fixture.id);
        REQUIRE(current);
        CHECK(simulation.world().treasury(kHouse) < 0);
        CHECK(current->pay_arrears_months == month - 7);
        CHECK(bool(current->flags & kArmyUnreliable) == (month == 10));
        CHECK(unreliable_denial(fixture, simulation.world()) == (month == 10));
    }
    CHECK(simulation.world().find_army(fixture.id)->morale_x100 == initial_morale - 4500);
    REQUIRE(simulation.submit(fixture.move(1)));
    CHECK(simulation.tick().external_commands.rejected == 1);
    CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);

    fund(simulation, 1000000);
    run_to(simulation, Date::from_ymd(1703, 11, 2));
    auto current = simulation.world().find_army(fixture.id);
    REQUIRE(current);
    CHECK(current->pay_arrears_months == 0);
    CHECK(current->morale_x100 == initial_morale - 4000);
    CHECK(bool(current->flags & kArmyUnreliable) == (initial_morale == 7500));
    CHECK(unreliable_denial(fixture, simulation.world()) == (initial_morale == 7500));
    run_to(simulation, Date::from_ymd(1703, 12, 2));
    current = simulation.world().find_army(fixture.id);
    REQUIRE(current);
    CHECK(current->pay_arrears_months == 0);
    CHECK(current->morale_x100 == initial_morale - 3500);
    CHECK((current->flags & kArmyUnreliable) == 0);
    CHECK(check_move(simulation.world(),
                     *fixture.config.army_rules,
                     fixture.config.army_routes.get(),
                     DynastyId(0),
                     {fixture.id, ProvinceId(1)})
              .empty());
    REQUIRE(simulation.submit(fixture.move(1)));
    CHECK(simulation.tick().external_commands.applied == 1);
}

TEST_CASE("army payroll: saving with a pending second arrears receipt resumes deterministically") {
    MovementFixture fixture;
    no_population(fixture.world);
    auto uninterrupted = payroll_sim(fixture.world, fixture.config);
    run_to(uninterrupted, Date::from_ymd(1703, 9, 1));
    REQUIRE(uninterrupted.world().find_army(fixture.id)->pay_arrears_months == 1);
    const auto pending = uninterrupted.pending_internal();
    REQUIRE(std::ranges::any_of(pending, [](const Command& command) {
        const auto* batch = std::get_if<cmd::ApplyArmyAttrition>(&command.payload);
        return batch && batch->reason == cmd::AttritionReason::Pay && batch->entries.size() == 1 &&
               batch->entries[0].arrears == 2;
    }));
    auto saved = deserialize_save(serialize_save(uninterrupted.world(), pending));
    REQUIRE(saved);
    CHECK(saved.value().pending_internal == std::vector<Command>(pending.begin(), pending.end()));
    auto resumed = payroll_sim(fixture.world, fixture.config);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (const auto date :
         {Date::from_ymd(1703, 9, 2), Date::from_ymd(1703, 10, 1), Date::from_ymd(1703, 10, 2)}) {
        run_to(uninterrupted, date);
        run_to(resumed, date);
        CHECK(resumed.world().compute_hash() == uninterrupted.world().compute_hash());
        CHECK(resumed.world().economy() == uninterrupted.world().economy());
        CHECK(std::ranges::equal(resumed.pending_internal(), uninterrupted.pending_internal()));
    }
    const auto* current = resumed.world().find_army(fixture.id);
    REQUIRE(current);
    CHECK(current->pay_arrears_months == 3);
    CHECK((current->flags & kArmyUnreliable) != 0);
    CHECK(unreliable_denial(fixture, resumed.world()));
}
