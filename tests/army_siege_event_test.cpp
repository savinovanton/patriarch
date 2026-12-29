#include "pat/sim/army/siege.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_systems.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

#include "army_battle_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

namespace {
SiegeId besiege(MovementFixture& f) {
    Fortress fort;
    fort.province = ProvinceId(0);
    fort.holder = FortHolder::Rebels;
    fort.garrison = fort.garrison_max = 400;
    REQUIRE(f.world.set_fortress(fort));
    Siege siege;
    siege.province = fort.province;
    siege.besieger_kind = OwnerKind::Dynasty;
    siege.besieger = DynastyId(0);
    siege.lead_army = f.id;
    siege.started = f.world.today();
    const auto id = f.world.add_siege(siege);
    REQUIRE(id);
    return *id;
}

std::shared_ptr<EventSet> siege_events() {
    auto set = std::make_shared<EventSet>();
    EventDef def;
    def.id = "test.siege_end";
    def.key = event_key(def.id);
    def.scope = ScopeKind::Province;
    def.on = {{action::kSiegeEnd, 0}};
    set->events.push_back(def);
    return set;
}

std::vector<Occurrence> siege_occurrences(const Dispatcher& dispatcher) {
    std::vector<Occurrence> result;
    for (const auto& occurrence : dispatcher.occurrences())
        if (occurrence.action == action::kSiegeEnd)
            result.push_back(occurrence);
    return result;
}

void dispatch(Dispatcher& dispatcher,
              MovementFixture& f,
              const CommandLog& log,
              const CommandChanges& changes) {
    dispatcher.run(f.world,
                   log.entries().subspan(changes.begin),
                   nullptr,
                   {},
                   {},
                   {},
                   {},
                   {},
                   {},
                   {},
                   changes.siege_ends);
}
}  // namespace

TEST_SUITE("army siege events") {
    TEST_CASE("accepted weekly capitulation announces code one once") {
        MovementFixture f;
        const auto siege = besiege(f);
        auto fort = *f.world.find_fortress(ProvinceId(0));
        fort.stores_days = 7;
        REQUIRE(f.world.set_fortress(fort));
        f.config.economy_rules =
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults());
        Simulation simulation(f.world, f.config);
        install_army_siege_system(simulation);
        std::optional<Command> receipt;
        for (int day = 0; day < 7 && !receipt; ++day) {
            simulation.tick();
            for (const auto& command : simulation.pending_internal())
                if (std::holds_alternative<cmd::AdvanceSiege>(command.payload))
                    receipt = command;
        }
        REQUIRE(receipt);
        REQUIRE(std::get<cmd::AdvanceSiege>(receipt->payload).end_kind == cmd::SiegeEnd::Capitulation);
        while (f.world.today() <= simulation.world().today())
            (void)f.world.advance_day();
        CommandLog log;
        CommandChanges changes;
        const auto result = process_commands(
            f.world, {&*receipt, 1}, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        REQUIRE(result.applied == 1);
        CHECK(result.rejected == 0);
        CHECK_FALSE(f.world.find_siege(siege));
        REQUIRE(changes.siege_ends.size() == 1);
        CHECK(changes.siege_ends[0].end_kind == 1);
        Dispatcher dispatcher(siege_events(), Catalog::engine());
        dispatch(dispatcher, f, log, changes);
        const auto occurrences = siege_occurrences(dispatcher);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].param == 1);
        CHECK(occurrences[0].provided[0] == Scope::make(ScopeKind::Dynasty, 0));
        CHECK(occurrences[0].provided[1] == Scope{});
        CHECK(dispatcher.launches().size() == 1);
    }

    TEST_CASE("actual attrition removal records one event at the accepted command boundary") {
        MovementFixture f;
        const auto siege = besiege(f);
        Dispatcher dispatcher(siege_events(), Catalog::engine());
        dispatcher.rebaseline(f.world);
        CommandLog log;
        log.append({f.world.today(), CommandSource::Internal, Rejection::None, {{}, cmd::SetAiOptions{}}});
        CommandChanges changes{log.size()};
        cmd::AttritionEntry survivor;
        survivor.army = f.id;
        survivor.supply_x100 = 9000;
        auto dissolved = survivor;
        dissolved.loss = {1999, 0, 0, 0};
        const std::array commands{
            Command{{}, cmd::DisbandArmy{9999}},
            Command{{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {survivor}}},
            Command{{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {dissolved}}},
            Command{{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {dissolved}}},
            Command{{}, cmd::SetProvinceOwner{ProvinceId(0), DynastyId(1)}}};
        const auto result = process_commands(
            f.world, commands, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        CHECK(result.applied == 3);
        CHECK(result.rejected == 2);
        CHECK_FALSE(f.world.find_siege(siege));
        REQUIRE(changes.siege_ends.size() == 1);
        const auto& change = changes.siege_ends.front();
        CHECK(change.command_index == 2);
        CHECK(change.province == ProvinceId(0));
        CHECK(change.besieger == DynastyId(0));
        CHECK_FALSE(change.holder.valid());
        CHECK(change.end_kind == static_cast<std::uint8_t>(cmd::SiegeEnd::Abandoned));
        dispatch(dispatcher, f, log, changes);
        const auto occurrences = siege_occurrences(dispatcher);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].param == 4);
        CHECK(occurrences[0].roots[0] == Scope::make(ScopeKind::Province, 0));
        CHECK(occurrences[0].provided[0] == Scope::make(ScopeKind::Dynasty, 0));
        CHECK(occurrences[0].provided[1] == Scope{});
        CHECK(dispatcher.launches().size() == 1);
        dispatcher.run(f.world, {});
        CHECK(siege_occurrences(dispatcher).empty());
    }

    TEST_CASE("expiry of a nonlead levy does not announce the lead siege ending") {
        MovementFixture f;
        auto lead = *f.world.find_army(f.id);
        lead.tag = ArmyTag::Levy;
        lead.levy_until = f.world.today();
        REQUIRE(f.world.remove_army(f.id));
        const auto created = f.world.create_army(lead);
        REQUIRE(created);
        f.id = *created;
        const auto supporting = f.world.create_army(lead);
        REQUIRE(supporting);
        const auto siege = besiege(f);
        CommandLog log;
        CommandChanges changes;
        const std::array commands{Command{{}, cmd::DisbandArmy{*supporting, cmd::ArmyDisbandReason::Expired}},
                                  Command{{}, cmd::DisbandArmy{f.id, cmd::ArmyDisbandReason::Expired}}};
        const auto result = process_commands(
            f.world, commands, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        CHECK(result.applied == 2);
        CHECK(result.rejected == 0);
        CHECK_FALSE(f.world.find_siege(siege));
        REQUIRE(changes.siege_ends.size() == 1);
        CHECK(changes.siege_ends[0].command_index == 1);
        CHECK(changes.siege_ends[0].end_kind == 4);
        Dispatcher dispatcher(siege_events(), Catalog::engine());
        dispatch(dispatcher, f, log, changes);
        REQUIRE(siege_occurrences(dispatcher).size() == 1);
        CHECK(dispatcher.launches().size() == 1);
    }

    TEST_CASE("accepted relief removal reaches the dispatcher through the tick context") {
        MovementFixture f;
        pat::test::army::decisive(f);
        (void)pat::test::army::add_rebels(f, ProvinceId(0), 4000);
        const auto siege = besiege(f);
        Simulation simulation(f.world, f.config);
        pat::test::army::install_battle(simulation);
        const auto dispatcher = install_event_systems(simulation, siege_events(), Catalog::engine());
        simulation.tick();
        CHECK(siege_occurrences(*dispatcher).empty());
        const auto* receipt = pat::test::army::pending_battle(simulation);
        REQUIRE(receipt);
        REQUIRE(receipt->report);
        CHECK(receipt->report->kind == BattleKind::Relief);
        REQUIRE(simulation.tick().internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_siege(siege));
        const auto occurrences = siege_occurrences(*dispatcher);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].param == 3);
        CHECK(dispatcher->launches().size() == 1);
        simulation.tick();
        CHECK(siege_occurrences(*dispatcher).empty());
    }
}
