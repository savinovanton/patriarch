#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/unrest.hpp"
#include "pat/sim/save.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;
using pat::test::army::MovementFixture;

namespace {
struct UprisingScene : MovementFixture {
    UprisingScene() {
        config.process_start_date = true;
        config.economy_rules =
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
    }
    void population(ProvinceId province = ProvinceId(0)) {
        CHECK(world.set_group_size(province, economy::Group::Peasants, 12000) == 12000);
        CHECK(world.set_group_size(province, economy::Group::Townsfolk, 800) == 800);
        CHECK(world.set_group_size(province, economy::Group::Cossacks, 1600) == 1600);
    }
    std::uint32_t uprising(ProvinceId province = ProvinceId(0), std::int32_t unrest = 82) {
        const auto seq = world.log_incident(economy::IncidentKind::Uprising, province, {}, unrest);
        REQUIRE(seq);
        return *seq;
    }
};

std::vector<cmd::SpawnInsurgents> spawns(const Simulation& simulation) {
    std::vector<cmd::SpawnInsurgents> result;
    for (const auto& command : simulation.pending_internal())
        if (const auto* order = std::get_if<cmd::SpawnInsurgents>(&command.payload))
            result.push_back(*order);
    return result;
}

std::uint32_t group_size(const World& world, ProvinceId province, economy::Group group) {
    return world.economy().groups.size[economy::group_row(province.index(), group)];
}

const Army* rebels_at_home(const World& world, ProvinceId home) {
    const auto& units = world.army().armies;
    const auto found = std::ranges::find_if(units, [home](const Army& unit) {
        return unit.owner_kind == OwnerKind::Rebels && unit.home == home;
    });
    return found == units.end() ? nullptr : &*found;
}

template <typename T>
std::size_t pending_count(const Simulation& simulation) {
    return static_cast<std::size_t>(
        std::ranges::count_if(simulation.pending_internal(), [](const Command& command) {
            return std::holds_alternative<T>(command.payload);
        }));
}
}  // namespace

TEST_SUITE("army uprising integration") {
    TEST_CASE("MIL-A8 consumes incident zero and removes exactly 518 people at the next boundary") {
        UprisingScene scene;
        scene.population();
        CHECK(scene.world.set_group_size(ProvinceId(0), economy::Group::Nobility, 100) == 100);
        CHECK(scene.world.set_group_size(ProvinceId(0), economy::Group::Clergy, 50) == 50);
        auto columns = scene.world.economy_columns_mut();
        columns.recruit_pool[0] = 77;
        columns.manpower_reserve[0] = 123;
        const auto before_population = scene.world.population_persons(ProvinceId(0));
        REQUIRE(scene.uprising() == 0);
        auto expected_rng = scene.world.rng();
        const auto roll = expected_rng.stream("army.rebels").next_u64();
        const auto expected = revolt_forces(*scene.config.army_rules, {12000, 800, 1600}, 82, roll);
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        const auto& first = simulation.tick();
        CHECK(first.internal_commands.applied == 0);
        CHECK(std::ranges::any_of(first.systems, [](const SystemRun& run) {
            return run.name == "army.rebels" && run.cadence == Cadence::Daily && run.ran;
        }));
        CHECK(simulation.world().army().meta.incident_cursor == 1);
        CHECK(simulation.world().economy().meta.next_incident_seq == 1);
        CHECK_FALSE(rebels_at_home(simulation.world(), ProvinceId(0)));
        CHECK(simulation.world().population_persons(ProvinceId(0)) == before_population);
        const auto orders = spawns(simulation);
        REQUIRE(orders.size() == 1);
        CHECK(orders[0].incident_seq == 0);
        CHECK(orders[0].comp == expected.comp);
        CHECK(orders[0].quality == expected.quality);
        CHECK(army_size(orders[0].comp) == 518);
        CHECK(orders[0].capture_fortress == 0);
        CHECK_FALSE(simulation.pending_internal()[0].actor.valid());
        CHECK(simulation.world().rng().save() == expected_rng.save());
        const auto& boundary = simulation.tick();
        CHECK(boundary.internal_commands.applied == 1);
        CHECK(boundary.internal_commands.rejected == 0);
        const auto* unit = rebels_at_home(simulation.world(), ProvinceId(0));
        REQUIRE(unit);
        CHECK(unit->tag == ArmyTag::Insurgents);
        CHECK_FALSE(unit->owner.valid());
        CHECK(unit->comp == expected.comp);
        CHECK(unit->quality == expected.quality);
        CHECK(unit->morale_x100 == 7000);
        CHECK(unit->supply_x100 == 6000);
        CHECK(simulation.world().population_persons(ProvinceId(0)) == before_population - 518);
        CHECK(group_size(simulation.world(), ProvinceId(0), economy::Group::Nobility) == 100);
        CHECK(group_size(simulation.world(), ProvinceId(0), economy::Group::Clergy) == 50);
        CHECK(group_size(simulation.world(), ProvinceId(0), economy::Group::Peasants) +
                  group_size(simulation.world(), ProvinceId(0), economy::Group::Townsfolk) +
                  group_size(simulation.world(), ProvinceId(0), economy::Group::Cossacks) ==
              14400 - 518);
        CHECK(simulation.world().economy().provinces.recruit_pool[0] == 77);
        CHECK(simulation.world().economy().dynasties.manpower_reserve[0] == 123);
        CHECK(simulation.world().army().meta.crown_manpower == scene.world.army().meta.crown_manpower);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        CHECK(simulation.pending_internal().empty());
    }

    TEST_CASE("uprisings occupy only weaker owner forts and recruit the field and garrison once") {
        struct Case {
            std::uint32_t total;
            FortHolder holder;
            std::uint32_t defending;
            std::uint32_t capacity;
            std::uint32_t occupying;
        };
        for (const auto row : {Case{518, FortHolder::Owner, 100, 400, 129},
                               Case{518, FortHolder::Owner, 100, 110, 110},
                               Case{240, FortHolder::Owner, 1, 400, 40},
                               Case{200, FortHolder::Owner, 1, 400, 0},
                               Case{518, FortHolder::Owner, 518, 600, 0},
                               Case{518, FortHolder::Owner, 519, 600, 0},
                               Case{518, FortHolder::Rebels, 100, 400, 0},
                               Case{518, FortHolder::Owner, 0, 0, 0}}) {
            CAPTURE(row.total);
            CAPTURE(row.holder);
            CAPTURE(row.defending);
            CAPTURE(row.capacity);
            UprisingScene scene;
            scene.population();
            auto rules = std::make_shared<ArmyRules>(*scene.config.army_rules);
            rules->limits_min_size = 200;
            rules->limits_max_size = row.total;
            scene.config.army_rules = rules;
            Fortress fort;
            fort.province = ProvinceId(0);
            fort.level = 2;
            fort.holder = row.holder;
            fort.garrison = row.defending;
            fort.garrison_max = row.capacity;
            fort.stores_days = 37;
            fort.wall_pm = 731;
            fort.levy_cooldown_until = scene.world.today() + 40;
            REQUIRE(scene.world.set_fortress(fort));
            const auto before_population = scene.world.population_persons(ProvinceId(0));
            (void)scene.uprising();
            Simulation simulation(scene.world, scene.config);
            install_army_rebel_system(simulation);
            (void)simulation.tick();
            const auto orders = spawns(simulation);
            REQUIRE(orders.size() == 1);
            CHECK(army_size(orders[0].comp) == row.total);
            CHECK(orders[0].capture_fortress == (row.occupying != 0));
            CHECK(simulation.world().population_persons(ProvinceId(0)) == before_population);
            CHECK(*simulation.world().find_fortress(ProvinceId(0)) == fort);
            const auto& report = simulation.tick();
            CHECK(report.internal_commands.applied == 1);
            CHECK(report.internal_commands.rejected == 0);
            const auto* unit = rebels_at_home(simulation.world(), ProvinceId(0));
            REQUIRE(unit);
            CHECK(unit->size() == row.total - row.occupying);
            CHECK(unit->size() >= 200);
            CHECK(unit->quality == orders[0].quality);
            CHECK(unit->morale_x100 == 7000);
            CHECK(unit->supply_x100 == 6000);
            CHECK(unit->pos_kind == PosKind::InProvince);
            CHECK_FALSE(simulation.world().find_army_orders(unit->id));
            if (row.occupying) {
                fort.holder = FortHolder::Rebels;
                fort.garrison = row.occupying;
                fort.stores_days = static_cast<std::uint16_t>(rules->rebels_capture_stores_days);
            }
            REQUIRE(simulation.world().find_fortress(ProvinceId(0)));
            CHECK(*simulation.world().find_fortress(ProvinceId(0)) == fort);
            CHECK(simulation.world().population_persons(ProvinceId(0)) == before_population - row.total);
            CHECK(simulation.pending_internal().empty());
        }
    }

    TEST_CASE("duplicate incidents coalesce and ineligible incidents consume no random draws") {
        UprisingScene scene;
        for (std::uint32_t p = 0; p < 4; ++p)
            scene.population(ProvinceId(p));
        (void)scene.world.set_group_size(ProvinceId(0), economy::Group::Peasants, 0);
        (void)scene.world.set_group_size(ProvinceId(0), economy::Group::Townsfolk, 0);
        (void)scene.world.set_group_size(ProvinceId(0), economy::Group::Cossacks, 0);
        (void)pat::test::army::add_rebels(scene, ProvinceId(1));
        (void)scene.uprising(ProvinceId(0));
        (void)scene.uprising(ProvinceId(1));
        (void)scene.uprising(ProvinceId());
        const auto accepted_seq = scene.uprising(ProvinceId(2));
        (void)scene.uprising(ProvinceId(2));
        const auto second_seq = scene.uprising(ProvinceId(3));
        auto expected_rng = scene.world.rng();
        const auto first_roll = expected_rng.stream("army.rebels").next_u64();
        const auto second_roll = expected_rng.stream("army.rebels").next_u64();
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        (void)simulation.tick();
        const auto orders = spawns(simulation);
        REQUIRE(orders.size() == 2);
        CHECK(orders[0].incident_seq == accepted_seq);
        CHECK(orders[1].incident_seq == second_seq);
        CHECK(orders[0].comp ==
              revolt_forces(*scene.config.army_rules, {12000, 800, 1600}, 82, first_roll).comp);
        CHECK(orders[1].comp ==
              revolt_forces(*scene.config.army_rules, {12000, 800, 1600}, 82, second_roll).comp);
        CHECK(simulation.world().army().meta.incident_cursor == scene.world.economy().meta.next_incident_seq);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        const auto& boundary = simulation.tick();
        CHECK(boundary.internal_commands.applied == 2);
        CHECK(boundary.internal_commands.rejected == 0);
        CHECK(simulation.pending_internal().empty());
        CHECK(simulation.world().rng().save() == expected_rng.save());
    }

    TEST_CASE("a bare rebel home retains a cooldown slot even while the regiment is away") {
        UprisingScene scene;
        for (std::uint32_t p = 5; p <= kMaxFortresses; ++p)
            REQUIRE(scene.world.create_province(
                        pat::core::StringId(100 + p), DynastyId(0), Fixed32::from_int(100)) == ProvinceId(p));
        for (std::uint32_t p = 1; p < kMaxFortresses; ++p) {
            Fortress fort;
            fort.province = ProvinceId(p);
            fort.garrison_max = 500;
            REQUIRE(scene.world.set_fortress(fort));
        }
        const auto id = pat::test::army::add_rebels(scene, ProvinceId(0));
        CHECK_FALSE(scene.world.find_fortress(ProvinceId(0)));
        Fortress last;
        last.province = ProvinceId(static_cast<std::uint32_t>(kMaxFortresses));
        last.garrison_max = 100;
        CHECK_FALSE(scene.world.set_fortress(last));
        auto moved = *scene.world.find_army(id);
        moved.province = ProvinceId(1);
        REQUIRE(scene.world.update_army(moved));
        const Command defeat{{}, cmd::DisbandArmy{id, cmd::ArmyDisbandReason::Defeated}};
        CommandLog log;
        const auto outcome =
            process_commands(scene.world, {&defeat, 1}, CommandSource::Internal, log, scene.content());
        REQUIRE(outcome.applied == 1);
        REQUIRE(scene.world.find_fortress(ProvinceId(0)));
        CHECK(scene.world.find_fortress(ProvinceId(0))->cooldown_only());
        CHECK(scene.world.army().fortresses.size() == kMaxFortresses);
    }

    TEST_CASE("expired cooldown slots are reclaimed without losing a real level-zero ostrog") {
        UprisingScene scene;
        for (std::uint32_t p = 0; p < 3; ++p) {
            Fortress row;
            row.province = ProvinceId(p);
            row.rebel_cooldown_until = scene.world.today();
            if (p == 1)
                row.garrison_max = 200;
            if (p == 2)
                row.levy_cooldown_until = scene.world.today() + 1;
            REQUIRE(scene.world.set_fortress(row));
        }
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        (void)simulation.tick();
        CHECK_FALSE(simulation.world().find_fortress(ProvinceId(0)));
        REQUIRE(simulation.world().find_fortress(ProvinceId(1)));
        CHECK_FALSE(simulation.world().find_fortress(ProvinceId(1))->cooldown_only());
        REQUIRE(simulation.world().find_fortress(ProvinceId(2)));
        (void)simulation.tick();
        CHECK_FALSE(simulation.world().find_fortress(ProvinceId(2)));
        CHECK(simulation.world().find_fortress(ProvinceId(1)));
    }

    TEST_CASE("simultaneous uprisings reserve all forty rebel slots before issuing receipts") {
        UprisingScene scene;
        for (std::uint32_t p = 5; p < 41; ++p)
            REQUIRE(scene.world.create_province(
                        pat::core::StringId(100 + p), DynastyId(0), Fixed32::from_int(100)) == ProvinceId(p));
        for (std::uint32_t p = 0; p < 41; ++p) {
            scene.population(ProvinceId(p));
            (void)scene.uprising(ProvinceId(p));
        }
        REQUIRE(scene.config.army_rules->limits_rebels == 40);
        auto expected_rng = scene.world.rng();
        for (int i = 0; i < 40; ++i)
            (void)expected_rng.stream("army.rebels").next_u64();
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        (void)simulation.tick();
        const auto orders = spawns(simulation);
        REQUIRE(orders.size() == 40);
        for (std::uint32_t p = 0; p < 40; ++p)
            CHECK(orders[p].province == ProvinceId(p));
        CHECK(simulation.world().army().meta.incident_cursor == 41);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        const auto& boundary = simulation.tick();
        CHECK(boundary.internal_commands.applied == 40);
        CHECK(boundary.internal_commands.rejected == 0);
        CHECK(simulation.world().army_count({OwnerKind::Rebels, {}}) == 40);
        CHECK_FALSE(rebels_at_home(simulation.world(), ProvinceId(40)));
        CHECK(simulation.pending_internal().empty());
        CHECK(simulation.world().rng().save() == expected_rng.save());
    }

    TEST_CASE("receipts reject outside sources, forged compositions, and duplicate delivery") {
        UprisingScene scene;
        scene.population();
        (void)scene.uprising();
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        (void)simulation.tick();
        REQUIRE(simulation.pending_internal().size() == 1);
        auto receipt = simulation.pending_internal()[0];
        auto world = simulation.world();
        const auto initial_population = world.population_persons(ProvinceId(0));
        CommandLog log;
        SUBCASE("external source") {
            const auto stats =
                process_commands(world, {&receipt, 1}, CommandSource::External, log, scene.content());
            CHECK(stats.applied == 0);
            CHECK(stats.rejected == 1);
        }
        SUBCASE("house actor") {
            receipt.actor = DynastyId(0);
            const auto stats =
                process_commands(world, {&receipt, 1}, CommandSource::Internal, log, scene.content());
            CHECK(stats.applied == 0);
            CHECK(stats.rejected == 1);
        }
        SUBCASE("composition with the right size but impossible artillery") {
            auto& order = std::get<cmd::SpawnInsurgents>(receipt.payload);
            REQUIRE(order.comp[0] > 0);
            --order.comp[0];
            ++order.comp[2];
            const auto stats =
                process_commands(world, {&receipt, 1}, CommandSource::Internal, log, scene.content());
            CHECK(stats.applied == 0);
            CHECK(stats.rejected == 1);
        }
        SUBCASE("incident outside the consumed exclusive upper bound") {
            std::get<cmd::SpawnInsurgents>(receipt.payload).incident_seq = world.army().meta.incident_cursor;
            const auto stats =
                process_commands(world, {&receipt, 1}, CommandSource::Internal, log, scene.content());
            CHECK(stats.applied == 0);
            CHECK(stats.rejected == 1);
        }
        SUBCASE("same receipt delivered twice") {
            const std::array commands{receipt, receipt};
            const auto stats =
                process_commands(world, commands, CommandSource::Internal, log, scene.content());
            CHECK(stats.applied == 1);
            CHECK(stats.rejected == 1);
            CHECK(world.population_persons(ProvinceId(0)) == initial_population - 518);
            CHECK(world.army_count({OwnerKind::Rebels, {}}) == 1);
            return;
        }
        CHECK(world.compute_hash() == simulation.world().compute_hash());
    }

    TEST_CASE("suppression starts cooldown and province relief while natural dissolution does neither") {
        for (const auto reason : {cmd::ArmyDisbandReason::Defeated, cmd::ArmyDisbandReason::Dissolved}) {
            UprisingScene scene;
            scene.population();
            auto columns = scene.world.economy_columns_mut();
            columns.unrest[0] = Fixed32::from_int(82);
            columns.control[0] = Fixed32::from_int(40);
            const auto insurgents = pat::test::army::add_rebels(scene, ProvinceId(0));
            Fortress fort;
            fort.province = ProvinceId(0);
            fort.holder = FortHolder::Rebels;
            fort.garrison = 100;
            fort.garrison_max = 400;
            REQUIRE(scene.world.set_fortress(fort));
            auto away = *scene.world.find_army(insurgents);
            away.province = ProvinceId(1);
            REQUIRE(scene.world.update_army(away));
            Simulation simulation(scene.world, scene.config);
            install_army_rebel_system(simulation);
            simulation.restore_state(scene.world, {{{}, cmd::DisbandArmy{insurgents, reason}}});
            const auto& removed = simulation.tick();
            CHECK(removed.internal_commands.applied == 1);
            CHECK(removed.internal_commands.rejected == 0);
            CHECK_FALSE(simulation.world().find_army(insurgents));
            const auto* cooldown = simulation.world().find_fortress(ProvinceId(0));
            if (reason == cmd::ArmyDisbandReason::Defeated) {
                REQUIRE(cooldown);
                CHECK(cooldown->rebel_cooldown_until == simulation.world().today() + 180);
                CHECK(pending_count<cmd::AdjustProvinceUnrest>(simulation) == 1);
                CHECK(pending_count<cmd::AdjustProvinceControl>(simulation) == 1);
                CHECK(pending_count<cmd::AdjustGroupMood>(simulation) == 0);
            } else {
                CHECK((!cooldown || cooldown->rebel_cooldown_until == kNoDate));
                CHECK(simulation.pending_internal().empty());
            }
            REQUIRE(cooldown);
            fort.holder = reason == cmd::ArmyDisbandReason::Defeated ? FortHolder::Rebels : FortHolder::Owner;
            if (reason == cmd::ArmyDisbandReason::Defeated)
                fort.rebel_cooldown_until = simulation.world().today() + 180;
            CHECK(*cooldown == fort);
            CHECK_FALSE(simulation.world().find_fortress(ProvinceId(1)));
            const auto& adjusted = simulation.tick();
            CHECK(adjusted.internal_commands.rejected == 0);
            CHECK(simulation.world().economy().provinces.unrest[0] ==
                  Fixed32::from_int(reason == cmd::ArmyDisbandReason::Defeated ? 62 : 82));
            CHECK(simulation.world().economy().provinces.control[0] ==
                  Fixed32::from_int(reason == cmd::ArmyDisbandReason::Defeated ? 50 : 40));
            CHECK(simulation.pending_internal().empty());
            auto next_uprising = simulation.world();
            REQUIRE(next_uprising.log_incident(economy::IncidentKind::Uprising, ProvinceId(0), {}, 82));
            auto expected_rng = next_uprising.rng();
            if (reason == cmd::ArmyDisbandReason::Dissolved)
                (void)expected_rng.stream("army.rebels").next_u64();
            simulation.restore_state(std::move(next_uprising), {});
            (void)simulation.tick();
            CHECK(spawns(simulation).size() == (reason == cmd::ArmyDisbandReason::Dissolved ? 1 : 0));
            CHECK(simulation.world().rng().save() == expected_rng.save());
        }
    }

    TEST_CASE("defeat away from home creates only a home cooldown row when no fortress exists") {
        UprisingScene scene;
        const auto insurgents = pat::test::army::add_rebels(scene, ProvinceId(2));
        REQUIRE(scene.world.move_army(insurgents, ProvinceId(1)));
        const Command disband{{}, cmd::DisbandArmy{insurgents, cmd::ArmyDisbandReason::Defeated}};
        CommandLog log;
        const auto report =
            process_commands(scene.world, {&disband, 1}, CommandSource::Internal, log, scene.content());
        CHECK(report.applied == 1);
        CHECK(report.rejected == 0);
        Fortress expected;
        expected.province = ProvinceId(2);
        expected.rebel_cooldown_until = scene.world.today() + 180;
        REQUIRE(scene.world.find_fortress(ProvinceId(2)));
        CHECK(*scene.world.find_fortress(ProvinceId(2)) == expected);
        CHECK_FALSE(scene.world.find_fortress(ProvinceId(1)));
        CHECK_FALSE(scene.world.find_army(insurgents));
    }

    TEST_CASE("a real severe battle defeat also lowers peasant mood once") {
        UprisingScene scene;
        scene.population();
        auto columns = scene.world.economy_columns_mut();
        columns.unrest[0] = Fixed32::from_int(82);
        columns.control[0] = Fixed32::from_int(40);
        const auto peasant = economy::group_row(0, economy::Group::Peasants);
        columns.mood[peasant] = Fixed32::from_int(30);
        const auto insurgents = pat::test::army::add_rebels(scene, ProvinceId(0), 300);
        Fortress fort;
        fort.province = ProvinceId(0);
        fort.holder = FortHolder::Rebels;
        fort.garrison = 100;
        fort.garrison_max = 400;
        REQUIRE(scene.world.set_fortress(fort));
        pat::test::army::decisive(scene);
        auto rules = std::make_shared<ArmyRules>(*scene.config.army_rules);
        rules->battle_loss_loser = 1000;
        rules->battle_max_loss = 1000;
        scene.config.army_rules = rules;
        auto report = resolve_battle(
            *rules, *scene.world.find_army(scene.id), *scene.world.find_army(insurgents), {}, 0, {});
        report.seq = scene.world.army().meta.next_report_seq;
        report.date = scene.world.today();
        report.province = ProvinceId(0);
        REQUIRE(report.winner_side == 0);
        REQUIRE(army_size(report.sides[1].losses) * 1000 / army_size(report.sides[1].comp_before) >= 500);
        Simulation simulation(scene.world, scene.config);
        install_army_rebel_system(simulation);
        simulation.restore_state(scene.world,
                                 {{{}, cmd::ResolveBattle{std::make_shared<const BattleReport>(report)}}});
        const auto& removed = simulation.tick();
        CHECK(removed.internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(insurgents));
        REQUIRE(simulation.world().find_fortress(ProvinceId(0)));
        fort.rebel_cooldown_until = simulation.world().today() + 180;
        CHECK(*simulation.world().find_fortress(ProvinceId(0)) == fort);
        REQUIRE(pending_count<cmd::AdjustGroupMood>(simulation) == 1);
        const auto& applied = simulation.tick();
        CHECK(applied.internal_commands.rejected == 0);
        CHECK(simulation.world().economy().groups.mood[peasant] == Fixed32::from_int(25));
        CHECK(simulation.world().economy().provinces.unrest[0] == Fixed32::from_int(62));
        CHECK(simulation.world().economy().provinces.control[0] == Fixed32::from_int(50));
        CHECK(simulation.pending_internal().empty());
    }

    TEST_CASE("pending receipt and a newer unconsumed incident survive save and continue identically") {
        UprisingScene scene;
        scene.population();
        scene.population(ProvinceId(1));
        (void)scene.uprising();
        Simulation live(scene.world, scene.config);
        install_army_rebel_system(live);
        (void)live.tick();
        REQUIRE(spawns(live).size() == 1);
        auto snapshot = live.world();
        REQUIRE(snapshot.log_incident(economy::IncidentKind::Uprising, ProvinceId(1), {}, 82) == 1);
        const std::vector<Command> pending(live.pending_internal().begin(), live.pending_internal().end());
        auto decoded =
            deserialize_save(serialize_save(snapshot, pending), nullptr, scene.config.army_routes.get());
        REQUIRE(decoded);
        Simulation loaded(scene.world, scene.config);
        install_army_rebel_system(loaded);
        loaded.restore_state(std::move(decoded.value().world), std::move(decoded.value().pending_internal));
        live.restore_state(std::move(snapshot), pending);
        for (int boundary = 0; boundary < 2; ++boundary) {
            CHECK(live.tick().internal_commands.rejected == 0);
            CHECK(loaded.tick().internal_commands.rejected == 0);
            CHECK(live.world().compute_hash() == loaded.world().compute_hash());
            CHECK(live.world().rng().save() == loaded.world().rng().save());
            CHECK(std::ranges::equal(live.pending_internal(), loaded.pending_internal()));
            CHECK(live.command_log() == loaded.command_log());
        }
        CHECK(live.world().army_count({OwnerKind::Rebels, {}}) == 2);
        CHECK(live.world().army().meta.incident_cursor == 2);
        CHECK(live.pending_internal().empty());
    }
}
