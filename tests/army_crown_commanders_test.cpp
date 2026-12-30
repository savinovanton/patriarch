#include "pat/sim/army/crown_commanders.hpp"
#include "pat/sim/court_rules.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using pat::core::Fixed32;

namespace {
struct CrownFixture : pat::test::army::MovementFixture {
    CrownFixture() { config.court_rules = std::make_shared<const CourtRules>(CourtRules::defaults()); }

    CharacterId officer(court::OfficeTypeId type, std::uint32_t seat = 0) {
        CharacterInit init;
        init.dynasty = DynastyId(0);
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills[static_cast<std::size_t>(Skill::Martial)] = Fixed32::from_int(14);
        const auto person = world.create_character(init);
        REQUIRE(person.valid());
        post(person, type, seat);
        return person;
    }

    void post(CharacterId person, court::OfficeTypeId type, std::uint32_t seat) {
        court::Office row;
        row.type = type;
        row.locus = seat;
        row.holder = person;
        row.since = world.today();
        row.flags = court::kOfficeBySystem;
        REQUIRE(world.add_court_office(row));
    }

    void crown(ArmyId army, ArmyTag tag = ArmyTag::Regular) {
        auto row = *world.find_army(army);
        row.owner_kind = OwnerKind::Crown;
        row.owner = {};
        row.tag = tag;
        REQUIRE(world.remove_army(army));
        const auto created = world.create_army(row);
        REQUIRE(created);
        if (army == id)
            id = *created;
    }

    ArmyId add(ArmyTag tag = ArmyTag::Regular, bool crown_owner = true) {
        auto row = *world.find_army(id);
        row.id = 0;
        row.commander = {};
        row.owner_kind = crown_owner ? OwnerKind::Crown : OwnerKind::Dynasty;
        row.owner = crown_owner ? DynastyId{} : DynastyId(0);
        row.tag = tag;
        const auto added = world.create_army(row);
        REQUIRE(added);
        return *added;
    }
};

std::vector<cmd::AssignCommander> assignments(const Simulation& simulation) {
    std::vector<cmd::AssignCommander> out;
    for (const auto& command : simulation.pending_internal())
        if (const auto* assignment = std::get_if<cmd::AssignCommander>(&command.payload))
            out.push_back(*assignment);
    return out;
}
}  // namespace

TEST_SUITE("army crown commanders") {
    TEST_CASE("opt in reserves colonels for guards before regular armies and never duplicates officers") {
        CrownFixture f;
        auto court = std::make_shared<CourtRules>(*f.config.court_rules);
        court->balance.max_offices_per_person = 2;  // Keep the intended multi-office candidate eligible.
        f.config.court_rules = std::move(court);
        const auto colonel = f.officer(8);
        const auto general = f.officer(9);
        f.post(colonel, 9, 1);  // One candidate can occur under multiple active offices.
        f.crown(f.id);
        const auto guard = f.add(ArmyTag::Guard);
        const auto vacant = f.add();
        const auto private_army = f.add(ArmyTag::Regular, false);

        Simulation untouched(f.world, f.config);
        untouched.tick();
        CHECK(assignments(untouched).empty());

        Simulation simulation(f.world, f.config);
        install_army_commander_system(simulation);
        simulation.tick();
        const auto pending = assignments(simulation);
        REQUIRE(pending.size() == 2);
        CHECK(pending[0] == cmd::AssignCommander{guard, colonel});
        CHECK(pending[1] == cmd::AssignCommander{f.id, general});
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_army(guard)->commander == colonel);
        CHECK(simulation.world().find_army(f.id)->commander == general);
        CHECK_FALSE(simulation.world().find_army(vacant)->commander.valid());
        CHECK_FALSE(simulation.world().find_army(private_army)->commander.valid());
        CHECK(assignments(simulation).empty());
    }

    TEST_CASE("command validation rejects a planned officer who becomes disgraced") {
        CrownFixture f;
        const auto general = f.officer(9);
        f.crown(f.id);
        Simulation simulation(f.world, f.config);
        install_army_commander_system(simulation);
        simulation.tick();
        REQUIRE(assignments(simulation).size() == 1);
        auto changed = simulation.world();
        REQUIRE(
            changed.set_court_disgrace({general, changed.today() + 10, court::DisgraceReason::Sovereign}));
        const auto hash = changed.compute_hash();
        CommandContent content;
        content.army = f.config.army_rules.get();
        content.court = f.config.court_rules.get();
        CommandLog log;
        const auto stats =
            process_commands(changed, simulation.pending_internal(), CommandSource::Internal, log, content);
        CHECK(stats.rejected == 1);
        CHECK(stats.applied == 0);
        CHECK(changed.compute_hash() == hash);
    }

    TEST_CASE("death cleanup works without court rules and does not replace house commanders") {
        for (const bool crown_owner : {false, true}) {
            CrownFixture f;
            const auto dead = f.officer(9);
            // This scenario installs commander cleanup without a court cleanup system.
            REQUIRE(f.world.remove_court_office(f.world.court_office_at(9, 0)->id));
            REQUIRE(f.world.assign_army_commander(f.id, dead));
            if (crown_owner)
                f.crown(f.id);
            auto row = *f.world.find_army(f.id);
            row.flags = kArmyUnreliable | kArmyResting;
            row.ready_on = f.world.today() + 10;
            REQUIRE(f.world.update_army(row));
            REQUIRE(f.world.die(dead, CauseOfDeath::Illness));
            CHECK(f.world.find_army(f.id)->commander == dead);
            f.config.court_rules.reset();
            Simulation simulation(f.world, f.config);
            install_army_commander_system(simulation);
            simulation.tick();
            REQUIRE(assignments(simulation).size() == 1);
            CHECK(assignments(simulation)[0] == cmd::AssignCommander{f.id, {}});
            CHECK(simulation.tick().internal_commands.rejected == 0);
            CHECK_FALSE(simulation.world().find_army(f.id)->commander.valid());
            CHECK(simulation.world().check_invariants().empty());
        }
    }

    TEST_CASE("vacant crown command after a noncombat death receives a living replacement") {
        CrownFixture f;
        const auto dead = f.officer(9);
        const auto replacement = f.officer(9, 1);
        f.crown(f.id);
        REQUIRE(f.world.assign_army_commander(f.id, dead));
        REQUIRE(f.world.die(dead, CauseOfDeath::Illness));
        Simulation simulation(f.world, f.config);
        install_army_commander_system(simulation);
        simulation.tick();
        REQUIRE(assignments(simulation).size() == 1);
        CHECK(assignments(simulation)[0] == cmd::AssignCommander{f.id, replacement});
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_army(f.id)->commander == replacement);
        simulation.tick();
        CHECK(assignments(simulation).empty());
    }

    TEST_CASE("real battle wound keeps an officer out of crown command for thirty days") {
        CrownFixture f;
        const auto wounded = f.officer(9);
        f.crown(f.id);
        REQUIRE(f.world.assign_army_commander(f.id, wounded));
        (void)pat::test::army::add_rebels(f, ProvinceId(0));
        auto rules = std::make_shared<ArmyRules>(*f.config.army_rules);
        rules->battle_kill_loser_pm = rules->battle_kill_winner_pm = 0;
        rules->battle_wound_loser_pm = rules->battle_wound_winner_pm = 1000;
        rules->battle_commander_gain = 0;  // Equal power guarantees the configured wound fate.
        f.config.army_rules = std::move(rules);
        Simulation simulation(f.world, f.config);
        pat::test::army::install_battle(simulation);
        install_army_commander_system(simulation);
        simulation.tick();
        REQUIRE(pat::test::army::pending_battle(simulation));
        CHECK(simulation.tick().internal_commands.rejected == 0);
        REQUIRE_FALSE(simulation.world().army().battle_log.empty());
        REQUIRE(simulation.world().find_army(f.id));
        CHECK_FALSE(simulation.world().find_army(f.id)->commander.valid());
        const auto until = simulation.world().army().battle_log.back().date + 30;
        while (simulation.world().today() < until) {
            CHECK(assignments(simulation).empty());
            CHECK(simulation.world().commander_recovering(wounded));
            REQUIRE(simulation.tick().internal_commands.rejected == 0);
        }
        CHECK_FALSE(simulation.world().commander_recovering(wounded));
        REQUIRE(assignments(simulation).size() == 1);
        CHECK(assignments(simulation)[0] == cmd::AssignCommander{f.id, wounded});
        CHECK(simulation.tick().internal_commands.rejected == 0);
        CHECK(simulation.world().find_army(f.id)->commander == wounded);
        CHECK(assignments(simulation).empty());
    }
}
