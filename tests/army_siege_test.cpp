#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::test::army::MovementFixture;
constexpr ProvinceId kFort(0);

struct SiegeScene : MovementFixture {
    explicit SiegeScene(Date date = Date::from_ymd(1703, 5, 1)) : MovementFixture(date) {
        config.economy_rules =
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
        auto unit = *world.find_army(id);
        unit.comp = {2400, 0, 0, 0};
        REQUIRE(world.update_army(unit));
        Fortress fort;
        fort.province = kFort;
        fort.level = 2;
        fort.holder = FortHolder::Rebels;
        fort.garrison = fort.garrison_max = 400;
        fort.stores_days = 90;
        REQUIRE(world.set_fortress(fort));
        (void)world.set_group_size(kFort, economy::Group::Townsfolk, 20'000);
        (void)economy::shift_province_control(world, kFort, Fixed32::from_int(-50));
        (void)economy::shift_province_unrest(
            world, economy::EconomyRules::defaults(), kFort, Fixed32::from_int(40));
    }

    Command order(ArmyId army = 0, DynastyId actor = DynastyId(0)) const {
        return {actor, cmd::OrderSiege{army == 0 ? id : army, kFort, 1}};
    }

    ArmyId join() {
        auto unit = *world.find_army(id);
        unit.comp = {1800, 0, 0, 0};
        const auto support = world.create_army(unit);
        REQUIRE(support);
        const auto command = order(*support);
        CommandLog log;
        REQUIRE(process_commands(world, {&command, 1}, CommandSource::External, log, content()).applied == 1);
        return *support;
    }

    void start() {
        const auto command = order();
        CommandLog log;
        const auto applied = process_commands(world, {&command, 1}, CommandSource::External, log, content());
        REQUIRE(applied.applied == 1);
        REQUIRE(applied.rejected == 0);
    }
};

void install_siege(Simulation& simulation) {
    pat::test::army::install_battle(simulation, true);
    install_army_siege_system(simulation);
}

bool has(const Denials& denials, ArmyDenial code) {
    return std::ranges::any_of(denials, [code](const Denial& denial) { return denial.code == code; });
}

const Command* pending_siege(const Simulation& simulation) {
    const auto commands = simulation.pending_internal();
    const auto found = std::ranges::find_if(commands, [](const Command& command) {
        return std::holds_alternative<cmd::AdvanceSiege>(command.payload);
    });
    return found == commands.end() ? nullptr : &*found;
}

void rejected_unchanged(World& world,
                        const Command& command,
                        CommandSource source,
                        const CommandContent& content) {
    const auto before = world.compute_hash();
    CommandLog log;
    const auto result = process_commands(world, {&command, 1}, source, log, content);
    CHECK(result.applied == 0);
    CHECK(result.rejected == 1);
    CHECK(world.compute_hash() == before);
}

}  // namespace

TEST_SUITE("army fortress siege") {
    TEST_CASE("orders authenticate a ready unit and reject incompatible state without mutation") {
        SiegeScene scene;
        const cmd::OrderSiege order{scene.id, kFort, 1};
        const auto before = scene.world.compute_hash();
        CHECK(check_siege(scene.world, DynastyId(0), order).empty());
        CHECK(has(check_siege(scene.world, DynastyId(1), order), ArmyDenial::NotOwner));
        CHECK(has(check_siege(scene.world, DynastyId(0), {scene.id, kFort, 2}), ArmyDenial::AssaultNotReady));
        CHECK(has(check_siege(scene.world, DynastyId(0), {999, kFort, 1}), ArmyDenial::UnknownArmy));
        CHECK(has(check_siege(scene.world, DynastyId(0), {scene.id, kFort, 0}), ArmyDenial::BadArgument));
        CHECK_FALSE(check_siege(scene.world, DynastyId(0), {scene.id, ProvinceId(1), 1}).empty());
        CHECK(scene.world.compute_hash() == before);
        rejected_unchanged(
            scene.world, scene.order(scene.id, DynastyId(1)), CommandSource::External, scene.content());

        auto unit = *scene.world.find_army(scene.id);
        unit.flags = kArmyTraining;
        unit.ready_on = scene.world.today() + 5;
        REQUIRE(scene.world.update_army(unit));
        CHECK(has(check_siege(scene.world, DynastyId(0), order), ArmyDenial::Training));
        rejected_unchanged(scene.world, scene.order(), CommandSource::External, scene.content());
        unit.flags = 0;
        unit.ready_on = kNoDate;
        REQUIRE(scene.world.update_army(unit));
        REQUIRE(scene.world.march_army(scene.id, ProvinceId(1), scene.world.today() + 7));
        CHECK_FALSE(check_siege(scene.world, DynastyId(0), order).empty());
        rejected_unchanged(scene.world, scene.order(), CommandSource::External, scene.content());
    }

    TEST_CASE("loyal and contested fortresses cannot be invested") {
        SiegeScene scene;
        auto fort = *scene.world.find_fortress(kFort);
        fort.holder = FortHolder::Owner;
        REQUIRE(scene.world.set_fortress(fort));
        CHECK(
            has(check_siege(scene.world, DynastyId(0), {scene.id, kFort, 1}), ArmyDenial::NoHostileFortress));
        rejected_unchanged(scene.world, scene.order(), CommandSource::External, scene.content());
        fort.holder = FortHolder::Rebels;
        REQUIRE(scene.world.set_fortress(fort));
        (void)pat::test::army::add_rebels(scene, kFort);
        CHECK_FALSE(check_siege(scene.world, DynastyId(0), {scene.id, kFort, 1}).empty());
        rejected_unchanged(scene.world, scene.order(), CommandSource::External, scene.content());
    }

    TEST_CASE("same side joins one siege while duplicate orders and a rival are rejected") {
        SiegeScene scene;
        scene.start();
        REQUIRE(scene.world.army().sieges.size() == 1);
        const auto siege = scene.world.army().sieges.front();
        CHECK(siege.lead_army == scene.id);
        CHECK(siege.started == scene.world.today());
        rejected_unchanged(scene.world, scene.order(), CommandSource::External, scene.content());
        auto support = *scene.world.find_army(scene.id);
        const auto friend_id = scene.world.create_army(support);
        REQUIRE(friend_id);
        const auto friendly = scene.order(*friend_id);
        CommandLog log;
        REQUIRE(process_commands(scene.world, {&friendly, 1}, CommandSource::External, log, scene.content())
                    .applied == 1);
        CHECK(scene.world.army().sieges.size() == 1);
        CHECK(scene.world.army().sieges.front() == siege);
        REQUIRE(scene.world.find_army_orders(*friend_id));
        CHECK(scene.world.find_army_orders(*friend_id)->items[0].kind == OrderKind::Siege);
        rejected_unchanged(scene.world, friendly, CommandSource::External, scene.content());
        support.owner = DynastyId(1);
        const auto rival_id = scene.world.create_army(support);
        REQUIRE(rival_id);
        CHECK(has(check_siege(scene.world, DynastyId(1), {*rival_id, kFort, 1}), ArmyDenial::SiegeExists));
        rejected_unchanged(
            scene.world, scene.order(*rival_id, DynastyId(1)), CommandSource::External, scene.content());
        CHECK(scene.world.check_invariants().empty());
    }

    TEST_CASE("internal fortress edits honor masks capacity cooldowns and active holder") {
        SiegeScene scene;
        auto original = *scene.world.find_fortress(kFort);
        original.rebel_cooldown_until = scene.world.today() + 20;
        original.levy_cooldown_until = scene.world.today() + 30;
        REQUIRE(scene.world.set_fortress(original));
        cmd::SetFortress edit{kFort, 255, FortHolder::None, 999, 44, 5000, cmd::kFortStores};
        const Command system{{}, edit};
        rejected_unchanged(scene.world, system, CommandSource::External, scene.content());
        rejected_unchanged(scene.world, {DynastyId(0), edit}, CommandSource::Internal, scene.content());
        CommandLog log;
        REQUIRE(process_commands(scene.world, {&system, 1}, CommandSource::Internal, log, scene.content())
                    .applied == 1);
        auto expected = original;
        expected.stores_days = 44;
        CHECK(*scene.world.find_fortress(kFort) == expected);
        edit.mask = cmd::kFortGarrison;
        edit.garrison = original.garrison_max + 1;
        rejected_unchanged(scene.world, {{}, edit}, CommandSource::Internal, scene.content());
        scene.start();
        edit.mask = cmd::kFortHolder;
        edit.holder = FortHolder::Owner;
        rejected_unchanged(scene.world, {{}, edit}, CommandSource::Internal, scene.content());
        CHECK(scene.world.find_fortress(kFort)->garrison_max == original.garrison_max);
        const Command create{
            {}, cmd::SetFortress{ProvinceId(1), 1, FortHolder::Owner, 77, 60, 900, cmd::kFortAll}};
        REQUIRE(process_commands(scene.world, {&create, 1}, CommandSource::Internal, log, scene.content())
                    .applied == 1);
        REQUIRE(scene.world.find_fortress(ProvinceId(1)));
        CHECK(scene.world.find_fortress(ProvinceId(1))->garrison_max == 77);
    }

    TEST_CASE("relief on the weekly slot supersedes hunger and unblocks the other besiegers") {
        SiegeScene scene;
        while (!is_weekly_slot(1, scene.world.today() + 1))
            (void)scene.world.advance_day();
        auto fort = *scene.world.find_fortress(kFort);
        fort.stores_days = 7;
        REQUIRE(scene.world.set_fortress(fort));
        scene.start();
        const auto support = scene.join();
        pat::test::army::decisive(scene);
        (void)pat::test::army::add_rebels(scene, kFort, 12000);
        Simulation live(scene.world, scene.config);
        install_siege(live);
        live.tick();
        const auto* battle = pat::test::army::pending_battle(live);
        REQUIRE(battle);
        REQUIRE(battle->report);
        CHECK(battle->report->kind == BattleKind::Relief);
        REQUIRE(battle->report->winner_side == 0);
        CHECK_FALSE(pending_siege(live));
        REQUIRE(live.tick().internal_commands.rejected == 0);
        CHECK(live.world().army().sieges.empty());
        CHECK_FALSE(live.world().find_army_orders(scene.id));
        CHECK_FALSE(live.world().find_army_orders(support));
        CHECK(*live.world().find_fortress(kFort) == fort);
        CHECK(live.world().check_invariants().empty());
    }

    TEST_CASE("a successful defence keeps the siege order and uses the survivors after supply") {
        SiegeScene scene;
        while (!is_weekly_slot(1, scene.world.today() + 1))
            (void)scene.world.advance_day();
        scene.start();
        pat::test::army::decisive(scene);
        (void)pat::test::army::add_rebels(scene, kFort, 500);
        Simulation live(scene.world, scene.config);
        install_siege(live);
        live.tick();
        const auto* battle = pat::test::army::pending_battle(live);
        REQUIRE(battle);
        REQUIRE(battle->report);
        REQUIRE(battle->report->winner_side == 1);
        REQUIRE(pending_siege(live));
        CHECK(live.tick().internal_commands.rejected == 0);
        REQUIRE(live.world().find_siege_at(kFort));
        CHECK(live.world().find_siege_at(kFort)->progress_pm > 0);
        REQUIRE(live.world().find_army_orders(scene.id));
        CHECK(live.world().find_army_orders(scene.id)->items[0].kind == OrderKind::Siege);
        CHECK(live.world().check_invariants().empty());
    }

    TEST_CASE("a depleted lead hands command to a survivor or abandons a deserted siege") {
        SiegeScene scene;
        auto unit = *scene.world.find_army(scene.id);
        unit.comp = {500, 0, 0, 0};
        REQUIRE(scene.world.update_army(unit));
        scene.start();
        ArmyId support = 0;
        SUBCASE("another force remains") {
            support = scene.join();
        }
        SUBCASE("no other force") {}
        Simulation live(scene.world, scene.config);
        install_army_siege_system(live);
        for (int day = 0; day < 7 && !pending_siege(live); ++day)
            live.tick();
        const auto* pending = pending_siege(live);
        REQUIRE(pending);
        const auto& receipt = std::get<cmd::AdvanceSiege>(pending->payload);
        CHECK(receipt.end_kind == (support ? cmd::SiegeEnd::None : cmd::SiegeEnd::Abandoned));
        CHECK(live.tick().internal_commands.rejected == 0);
        CHECK_FALSE(live.world().find_army(scene.id));
        if (support) {
            REQUIRE(live.world().find_siege_at(kFort));
            CHECK(live.world().find_siege_at(kFort)->lead_army == support);
        } else {
            CHECK_FALSE(live.world().find_siege_at(kFort));
            CHECK(live.world().find_fortress(kFort)->holder == FortHolder::Rebels);
        }
        CHECK(live.world().check_invariants().empty());
    }

    TEST_CASE("a monthly payday charges desertion on the men remaining after the siege") {
        auto slot = Date::from_ymd(1703, 5, 1);
        while (!is_weekly_slot(1, slot))
            slot = slot.first_of_next_month();
        SiegeScene scene(slot - 1);
        auto unit = *scene.world.find_army(scene.id);
        unit.pay_arrears_months = 1;
        REQUIRE(scene.world.update_army(unit));
        REQUIRE(scene.world.post_money(
                    economy::AccountRef::of(unit.owner), economy::LedgerCode::ArmyUpkeep, -1) == -1);
        REQUIRE(scene.world.close_ledger_month(slot));
        scene.start();
        Simulation live(scene.world, scene.config);
        install_army_siege_system(live);
        install_army_ledger_systems(live);
        live.tick();
        const auto* pending = pending_siege(live);
        REQUIRE(pending);
        auto receipt = std::get<cmd::AdvanceSiege>(pending->payload);
        REQUIRE(receipt.losses.size() == 1);
        const auto losses = army_size(receipt.losses[0].loss);
        REQUIRE(losses > 0);
        CHECK(live.tick().internal_commands.rejected == 0);
        const auto* survivor = live.world().find_army(scene.id);
        REQUIRE(survivor);
        CHECK(survivor->pay_arrears_months == 2);
        CHECK(survivor->size() < unit.size() - losses);
        CHECK(live.world().check_invariants().empty());
    }

    TEST_CASE("MIL-A4 thirteen weekly receipts restore pending state and liberate once") {
        SiegeScene scene;
        scene.start();
        const auto siege_id = scene.world.army().sieges.front().id;
        const auto before_preview = scene.world.compute_hash();
        economy::Breakdown breakdown;
        const auto preview = siege_forecast(scene.world, *scene.config.army_rules, siege_id, &breakdown);
        REQUIRE(preview);
        CHECK(preview->siege.progress_pm == 65);
        CHECK(breakdown.total() == 65);
        CHECK(breakdown.is_consistent());
        CHECK_FALSE(siege_forecast(scene.world, *scene.config.army_rules, siege_id + 1));
        CHECK(scene.world.compute_hash() == before_preview);
        Simulation live(scene.world, scene.config);
        install_siege(live);
        std::unique_ptr<Simulation> restored;
        std::size_t receipts = 0, restore_log_offset = 0;
        std::optional<Command> previous;
        Date issued_on = kNoDate;
        for (int day = 0; day < 92; ++day) {
            const auto& tick = live.tick();
            CHECK(tick.internal_commands.rejected == 0);
            if (previous) {
                const auto& receipt = std::get<cmd::AdvanceSiege>(previous->payload);
                CHECK(live.world().today() == issued_on + 1);
                if (receipt.step != cmd::SiegeStep::End) {
                    REQUIRE(live.world().find_siege(siege_id));
                    CHECK(live.world().find_siege(siege_id)->progress_pm == receipt.progress_pm);
                    CHECK(live.world().find_fortress(kFort)->stores_days == receipt.stores_days);
                } else {
                    CHECK_FALSE(live.world().find_siege(siege_id));
                }
            }
            previous.reset();
            if (restored) {
                CHECK(restored->tick().internal_commands.rejected == 0);
                CHECK(restored->world().compute_hash() == live.world().compute_hash());
                CHECK(std::ranges::equal(restored->pending_internal(), live.pending_internal()));
            }
            if (const auto* command = pending_siege(live)) {
                const auto& receipt = std::get<cmd::AdvanceSiege>(command->payload);
                CHECK(receipt.siege == siege_id);
                CHECK(is_weekly_slot(siege_id, live.world().today()));
                ++receipts;
                CHECK(receipt.step == (receipts == 13 ? cmd::SiegeStep::End : cmd::SiegeStep::Weekly));
                CHECK(receipt.end_kind ==
                      (receipts == 13 ? cmd::SiegeEnd::Capitulation : cmd::SiegeEnd::None));
                previous = *command;
                issued_on = live.world().today();
                if (receipts == 6) {
                    auto saved = deserialize_save(serialize_save(live.world(), live.pending_internal()),
                                                  nullptr,
                                                  scene.config.army_routes.get());
                    REQUIRE(saved);
                    restored = std::make_unique<Simulation>(scene.world, scene.config);
                    install_siege(*restored);
                    restored->restore_state(std::move(saved.value().world),
                                            std::move(saved.value().pending_internal));
                    CHECK(restored->world().compute_hash() == live.world().compute_hash());
                    CHECK(std::ranges::equal(restored->pending_internal(), live.pending_internal()));
                    restore_log_offset = live.command_log().size();
                }
            }
        }
        CHECK(receipts == 13);
        REQUIRE(restored);
        CHECK(std::ranges::equal(restored->command_log().entries(),
                                 live.command_log().entries().subspan(restore_log_offset)));
        CHECK_FALSE(live.world().find_siege(siege_id));
        const auto* liberated = live.world().find_fortress(kFort);
        REQUIRE(liberated);
        CHECK(liberated->holder == FortHolder::Owner);
        CHECK(liberated->garrison == std::min<std::uint32_t>(100, liberated->garrison_max));
        CHECK_FALSE(live.world().find_army_orders(scene.id));
        CHECK(live.world().economy().provinces.control[kFort.index()] == Fixed32::from_int(60));
        CHECK(live.world().economy().provinces.unrest[kFort.index()] == Fixed32::from_int(30));
        CHECK(live.world().check_invariants().empty());
    }

    TEST_CASE("retaking caps the replacement garrison to fortress capacity and applies effects once") {
        SiegeScene scene;
        auto fort = *scene.world.find_fortress(kFort);
        fort.garrison = fort.garrison_max = 60;
        fort.stores_days = 1;
        REQUIRE(scene.world.set_fortress(fort));
        scene.start();
        Simulation simulation(scene.world, scene.config);
        install_siege(simulation);
        for (int day = 0; day < 15; ++day)
            CHECK(simulation.tick().internal_commands.rejected == 0);
        REQUIRE(simulation.world().find_fortress(kFort));
        CHECK(simulation.world().find_fortress(kFort)->holder == FortHolder::Owner);
        CHECK(simulation.world().find_fortress(kFort)->garrison == 60);
        CHECK(simulation.world().find_fortress(kFort)->garrison_max == 60);
        CHECK(simulation.world().army().sieges.empty());
        CHECK_FALSE(simulation.world().find_army_orders(scene.id));
        CHECK(simulation.world().economy().provinces.control[kFort.index()] == Fixed32::from_int(60));
        CHECK(simulation.world().economy().provinces.unrest[kFort.index()] == Fixed32::from_int(30));
    }

    TEST_CASE("weekly receipts reject injection corruption ineligibility and duplicate application") {
        SiegeScene scene;
        scene.start();
        Simulation live(scene.world, scene.config);
        install_siege(live);
        for (int day = 0; day < 8 && !pending_siege(live); ++day)
            live.tick();
        const auto* pending = pending_siege(live);
        REQUIRE(pending);
        const Command receipt = *pending;
        World due = live.world();
        (void)due.advance_day();
        rejected_unchanged(due, receipt, CommandSource::External, scene.content());
        rejected_unchanged(due, {DynastyId(0), receipt.payload}, CommandSource::Internal, scene.content());
        auto corrupt = std::get<cmd::AdvanceSiege>(receipt.payload);
        ++corrupt.progress_pm;
        rejected_unchanged(due, {{}, corrupt}, CommandSource::Internal, scene.content());
        corrupt = std::get<cmd::AdvanceSiege>(receipt.payload);
        ++corrupt.garrison_loss;
        rejected_unchanged(due, {{}, corrupt}, CommandSource::Internal, scene.content());
        corrupt = std::get<cmd::AdvanceSiege>(receipt.payload);
        REQUIRE_FALSE(corrupt.losses.empty());
        ++corrupt.losses[0].loss[0];
        rejected_unchanged(due, {{}, corrupt}, CommandSource::Internal, scene.content());
        corrupt = std::get<cmd::AdvanceSiege>(receipt.payload);
        corrupt.siege += 100;
        rejected_unchanged(due, {{}, corrupt}, CommandSource::Internal, scene.content());
        World ineligible = due;
        auto unit = *ineligible.find_army(scene.id);
        unit.flags = kArmyTraining;
        unit.ready_on = ineligible.today() + 5;
        REQUIRE(ineligible.update_army(unit));
        rejected_unchanged(ineligible, receipt, CommandSource::Internal, scene.content());
        CommandLog log;
        REQUIRE(process_commands(due, {&receipt, 1}, CommandSource::Internal, log, scene.content()).applied ==
                1);
        rejected_unchanged(due, receipt, CommandSource::Internal, scene.content());
    }
}
