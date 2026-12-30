#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::add_rebels;
using pat::test::army::install_battle;
using pat::test::army::MovementFixture;
using pat::test::army::pending_battle;

using pat::test::army::decisive;

CharacterId leader(MovementFixture& f) {
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1663, 10, 1);
    const auto person = f.world.create_character(init);
    REQUIRE(person.valid());
    REQUIRE(f.world.assign_army_commander(f.id, person));
    return person;
}

std::vector<const BattleReport*> receipts(const Simulation& simulation) {
    std::vector<const BattleReport*> result;
    for (const auto& command : simulation.pending_internal()) {
        const auto* receipt = std::get_if<cmd::ResolveBattle>(&command.payload);
        if (receipt && receipt->report)
            result.push_back(receipt->report.get());
    }
    return result;
}
}  // namespace

TEST_SUITE("army field battle") {
    TEST_CASE("the survivor fights the next army at reduced strength and exactly two draws are spent") {
        MovementFixture f;
        decisive(f);
        const auto first = add_rebels(f, ProvinceId(0), 2500);
        const auto second = add_rebels(f, ProvinceId(0), 2500);
        auto strong = *f.world.find_army(f.id);
        strong.comp[0] = 12'000;
        REQUIRE(f.world.update_army(strong));
        auto rng = f.world.rng();
        auto& stream = rng.stream("army.battle");
        const auto roll_one = stream.next_u64() % 1000;
        const auto roll_two = stream.next_u64() % 1000;
        Simulation simulation(f.world, f.config);
        install_battle(simulation, true);
        simulation.tick();
        const auto reports = receipts(simulation);
        REQUIRE(reports.size() == 2);
        const auto a = *reports.front();
        const auto b = *reports.back();
        CHECK(a.seq == 1);
        CHECK(b.seq == 2);
        CHECK(a.roll == roll_one);
        CHECK(b.roll == roll_two);
        CHECK(simulation.world().rng().save() == rng.save());
        CHECK(a.sides[1].army == first);
        CHECK(b.sides[1].army == second);
        CHECK(a.winner_side == 0);
        CHECK(b.winner_side == 0);
        CHECK(a.sides[0].army == f.id);
        CHECK(b.sides[0].army == f.id);
        CHECK(a.sides[0].losses[0] > 0);
        CHECK(b.sides[0].comp_before[0] == strong.comp[0] - a.sides[0].losses[0]);
        CHECK(b.sides[0].morale_before == a.sides[0].morale_after);
        CHECK(b.sides[0].mult_pm[static_cast<std::size_t>(BattleMult::Experience)] ==
              f.config.army_rules->battle_experience_base + f.config.army_rules->battle_experience_winner);
        REQUIRE(simulation.tick().internal_commands.rejected == 0);
        REQUIRE(simulation.world().army().battle_log.size() == 2);
        CHECK(simulation.world().army_index().contested.empty());
        const auto* survivor = simulation.world().find_army(f.id);
        REQUIRE(survivor);
        CHECK(survivor->wins == 2);
        CHECK(survivor->battles == 2);
        CHECK(survivor->comp[0] == b.sides[0].comp_before[0] - b.sides[0].losses[0]);
        CHECK(simulation.world().check_invariants().empty());
    }

    TEST_CASE("a surrounded loser takes the extra losses once per day even with a second opponent") {
        MovementFixture f;
        decisive(f);
        REQUIRE(f.world.move_army(f.id, ProvinceId(4)));
        const auto trapped = add_rebels(f, ProvinceId(4), 1000);
        auto support = *f.world.find_army(f.id);
        REQUIRE(f.world.create_army(support));
        Simulation simulation(f.world, f.config);
        install_battle(simulation);
        simulation.tick();
        const auto reports = receipts(simulation);
        REQUIRE(reports.size() == 1);
        CHECK_FALSE(reports[0]->retreat_to.valid());
        CHECK(reports[0]->sides[1].army == trapped);
        CHECK(reports[0]->sides[1].morale_after == 0);
        CHECK(army_size(reports[0]->sides[1].losses) > 400);
        REQUIRE(simulation.tick().internal_commands.rejected == 0);
        const auto* survivor = simulation.world().find_army(trapped);
        REQUIRE(survivor);
        CHECK(survivor->battles == 1);
        CHECK(survivor->pos_kind == PosKind::InProvince);
        CHECK(survivor->morale_x100 == 0);
        CHECK(simulation.world().army().battle_log.size() == 1);
    }

    TEST_CASE("relief joins the rebel garrison to the attack and dislodges a defeated besieger") {
        MovementFixture f;
        decisive(f);
        const auto insurgents = add_rebels(f, ProvinceId(0), 4000);
        Fortress fort;
        fort.province = ProvinceId(0);
        fort.level = 2;
        fort.holder = FortHolder::Rebels;
        fort.garrison = fort.garrison_max = 400;
        REQUIRE(f.world.set_fortress(fort));
        Siege siege;
        siege.province = fort.province;
        siege.besieger_kind = OwnerKind::Dynasty;
        siege.besieger = DynastyId(0);
        siege.lead_army = f.id;
        siege.started = f.world.today();
        const auto siege_id = f.world.add_siege(siege);
        REQUIRE(siege_id);
        Simulation simulation(f.world, f.config);
        install_battle(simulation);
        simulation.tick();
        const auto* order = pending_battle(simulation);
        REQUIRE(order);
        REQUIRE(order->report);
        const auto report = *order->report;
        CHECK(report.kind == BattleKind::Relief);
        CHECK(report.siege == *siege_id);
        CHECK(report.sides[0].army == insurgents);
        CHECK(report.sides[1].army == f.id);
        const auto field = estimate_battle(
            *f.config.army_rules, *f.world.find_army(insurgents), *f.world.find_army(f.id), {});
        CHECK(report.sides[0].power == field.sides[0].power + 120);
        CHECK(report.winner_side == 0);
        REQUIRE(simulation.tick().internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_siege(*siege_id));
        REQUIRE(simulation.world().find_fortress(fort.province));
        CHECK(*simulation.world().find_fortress(fort.province) == fort);
        CHECK(simulation.world().check_invariants().empty());
    }

    TEST_CASE("one draw decides a commander's fate and separate commands apply health or death") {
        for (const bool fatal : {false, true}) {
            CAPTURE(fatal);
            MovementFixture f;
            (void)add_rebels(f, ProvinceId(0));
            const auto person = leader(f);
            const auto house = DynastyId(0);
            f.world.add_honor(house, 50);
            const auto honor = f.world.dynasties().honor[house.index()];
            auto rules = std::make_shared<ArmyRules>(*f.config.army_rules);
            rules->battle_kill_loser_pm = rules->battle_kill_winner_pm = fatal ? 1000 : 0;
            rules->battle_wound_loser_pm = rules->battle_wound_winner_pm = fatal ? 0 : 1000;
            f.config.army_rules = std::move(rules);
            Simulation simulation(f.world, f.config);
            install_battle(simulation);
            simulation.tick();
            const auto* pending = pending_battle(simulation);
            REQUIRE(pending);
            REQUIRE(pending->report);
            const auto report = *pending->report;
            const auto& side = report.sides[0];
            REQUIRE(side.army == f.id);
            CHECK(side.commander == person);
            CHECK(side.fate == (fatal ? CommanderFate::Killed : CommanderFate::Wounded));
            const bool won = report.winner_side == 0;
            const auto orders = simulation.pending_internal();
            REQUIRE(orders.size() == 3);
            REQUIRE(std::holds_alternative<cmd::ResolveBattle>(orders[0].payload));
            const auto* standing = std::get_if<cmd::AdjustHonorWithReason>(&orders[1].payload);
            REQUIRE(standing);
            CHECK(standing->reason == (won ? 451 : 452));
            CHECK(std::holds_alternative<cmd::Die>(orders[2].payload) == fatal);
            CHECK(std::holds_alternative<cmd::AdjustHealth>(orders[2].payload) == !fatal);
            REQUIRE(simulation.tick().internal_commands.rejected == 0);
            const auto* unit = simulation.world().find_army(f.id);
            REQUIRE(unit);
            CHECK_FALSE(unit->commander.valid());
            CHECK(simulation.world().dynasties().honor[house.index()] == honor + (won ? 3 : -2));
            const auto& people = simulation.world().characters();
            CHECK(simulation.world().is_alive(person) == !fatal);
            if (fatal) {
                CHECK(people.cause_of_death[person.index()] == static_cast<std::uint8_t>(CauseOfDeath::War));
            } else {
                CHECK(people.health[person.index()] == pat::core::Fixed32::from_int(75));
            }
            CHECK(simulation.world().check_invariants().empty());
        }
    }

    TEST_CASE("defeating rebels earns favour for the commander's house only on crown land") {
        for (const bool crown : {false, true}) {
            CAPTURE(crown);
            MovementFixture f;
            decisive(f);
            (void)add_rebels(f, ProvinceId(0), 700);
            if (crown)
                REQUIRE(f.world.set_province_owner_kind(ProvinceId(0), economy::OwnerKind::Crown));
            (void)leader(f);
            f.config.court_rules = std::make_shared<const CourtRules>(CourtRules::defaults());
            const auto before = f.world.court_favor_x100(DynastyId(0));
            Simulation simulation(f.world, f.config);
            install_battle(simulation);
            simulation.tick();
            REQUIRE(simulation.tick().internal_commands.rejected == 0);
            CHECK(simulation.world().court_favor_x100(DynastyId(0)) == before + (crown ? 100 : 0));
        }
    }

    TEST_CASE("malformed or stale receipts cannot change either army or append to the ring") {
        MovementFixture f;
        (void)add_rebels(f, ProvinceId(0));
        Simulation simulation(f.world, f.config);
        install_battle(simulation);
        simulation.tick();
        const auto* order = pending_battle(simulation);
        REQUIRE(order);
        REQUIRE(order->report);
        auto world = simulation.world();
        const auto hash = world.compute_hash();
        CommandLog log;
        for (int defect = 0; defect < 6; ++defect) {
            CAPTURE(defect);
            auto report = *order->report;
            auto& loser = report.sides[1 - report.winner_side];
            switch (defect) {
                case 0:
                    ++report.seq;
                    break;
                case 1:
                    ++report.sides[1].comp_before[0];
                    break;
                case 2:
                    loser.losses[0] = loser.comp_before[0] + 1;
                    break;
                case 3:
                    report.retreat_to = ProvinceId(4);
                    break;
                case 4:
                    report.winner_side = static_cast<std::uint8_t>(1 - report.winner_side);
                    break;
                default:
                    break;
            }
            const Command command{
                {}, cmd::ResolveBattle{defect == 5 ? nullptr : std::make_shared<const BattleReport>(report)}};
            const auto stats =
                process_commands(world, {&command, 1}, CommandSource::Internal, log, f.content());
            CHECK(stats.rejected == 1);
            CHECK(world.compute_hash() == hash);
        }
    }
}
