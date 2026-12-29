#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_systems.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <vector>

#include "army_battle_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;
using pat::test::army::MovementFixture;

namespace {
std::shared_ptr<EventSet> rebel_events() {
    auto set = std::make_shared<EventSet>();
    EventDef def;
    def.id = "test.rebels_defeated";
    def.key = event_key(def.id);
    def.scope = ScopeKind::Province;
    def.on = {{action::kRebelsDefeated, 0}};
    set->events.push_back(def);
    return set;
}

std::vector<Occurrence> rebel_occurrences(const Dispatcher& dispatcher) {
    std::vector<Occurrence> result;
    for (const auto& occurrence : dispatcher.occurrences())
        if (occurrence.action == action::kRebelsDefeated)
            result.push_back(occurrence);
    return result;
}

void dispatch(Dispatcher& dispatcher,
              World& world,
              std::span<const LoggedCommand> applied,
              std::span<const RebelEndChange> changes) {
    dispatcher.run(world, applied, nullptr, {}, {}, {}, {}, {}, {}, {}, {}, changes);
}
}  // namespace

TEST_SUITE("army rebel events") {
    TEST_CASE("actual defeated and naturally dissolved forces announce their homes once") {
        MovementFixture f;
        const auto first = pat::test::army::add_rebels(f, ProvinceId(0));
        const auto second = pat::test::army::add_rebels(f, ProvinceId(1));
        CommandLog log;
        CommandChanges changes;
        const std::array commands{Command{{}, cmd::DisbandArmy{9999, cmd::ArmyDisbandReason::Defeated}},
                                  Command{{}, cmd::DisbandArmy{first, cmd::ArmyDisbandReason::Defeated}},
                                  Command{{}, cmd::DisbandArmy{second, cmd::ArmyDisbandReason::Dissolved}}};
        const auto result = process_commands(
            f.world, commands, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        REQUIRE(result.applied == 2);
        CHECK(result.rejected == 1);
        CHECK_FALSE(f.world.find_army(first));
        CHECK_FALSE(f.world.find_army(second));
        REQUIRE(changes.rebel_ends.size() == 2);
        CHECK(changes.rebel_ends[0].command_index == 1);
        CHECK(changes.rebel_ends[1].command_index == 2);
        Dispatcher dispatcher(rebel_events(), Catalog::engine());
        dispatch(dispatcher, f.world, log.entries(), changes.rebel_ends);
        const auto occurrences = rebel_occurrences(dispatcher);
        REQUIRE(occurrences.size() == 2);
        for (std::size_t i = 0; i < occurrences.size(); ++i) {
            CHECK(occurrences[i].roots[0] == Scope::make(ScopeKind::Province, static_cast<std::uint32_t>(i)));
            CHECK(occurrences[i].provided[0] == Scope{});
            CHECK(occurrences[i].param == changes.rebel_ends[i].lost_pm);
        }
        CHECK(dispatcher.launches().size() == 2);
        dispatcher.run(f.world, {});
        CHECK(rebel_occurrences(dispatcher).empty());
    }

    TEST_CASE("one supply batch can announce several actual removals at different homes") {
        MovementFixture f;
        const auto minimum =
            static_cast<std::uint32_t>(minimum_army_size(*f.config.army_rules, ArmyTag::Insurgents));
        REQUIRE(minimum > 1);
        std::array<ArmyId, 2> rebels{};
        std::vector<cmd::AttritionEntry> losses;
        for (std::size_t i = 0; i < rebels.size(); ++i) {
            rebels[i] =
                pat::test::army::add_rebels(f, ProvinceId(static_cast<std::uint32_t>(i + 1)), minimum);
            REQUIRE(f.world.move_army(rebels[i], ProvinceId(0)));
            const auto& row = *f.world.find_army(rebels[i]);
            cmd::AttritionEntry entry;
            entry.army = rebels[i];
            entry.loss = {1, 0, 0, 0};
            entry.supply_x100 = row.supply_x100;
            losses.push_back(entry);
        }
        const Command command{{},
                              cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, losses}};
        CommandLog log;
        CommandChanges changes;
        const auto result = process_commands(
            f.world, {&command, 1}, CommandSource::Internal, log, f.content(), nullptr, nullptr, &changes);
        REQUIRE(result.applied == 1);
        for (const auto id : rebels)
            CHECK_FALSE(f.world.find_army(id));
        REQUIRE(changes.rebel_ends.size() == 2);
        Dispatcher dispatcher(rebel_events(), Catalog::engine());
        dispatch(dispatcher, f.world, log.entries(), changes.rebel_ends);
        const auto occurrences = rebel_occurrences(dispatcher);
        REQUIRE(occurrences.size() == 2);
        for (std::size_t i = 0; i < occurrences.size(); ++i) {
            CHECK(changes.rebel_ends[i].command_index == 0);
            CHECK(occurrences[i].roots[0] ==
                  Scope::make(ScopeKind::Province, static_cast<std::uint32_t>(i + 1)));
            CHECK(occurrences[i].provided[0] == Scope{});
            CHECK(occurrences[i].param == changes.rebel_ends[i].lost_pm);
        }
    }

    TEST_CASE("battle removal reaches the tick dispatcher at the rebel home with the victor house") {
        MovementFixture f;
        pat::test::army::decisive(f);
        REQUIRE(f.world.move_army(f.id, ProvinceId(4)));
        const auto minimum =
            static_cast<std::uint32_t>(minimum_army_size(*f.config.army_rules, ArmyTag::Insurgents));
        const auto rebel = pat::test::army::add_rebels(f, ProvinceId(0), minimum);
        REQUIRE(f.world.move_army(rebel, ProvinceId(4)));
        Simulation simulation(f.world, f.config);
        pat::test::army::install_battle(simulation);
        const auto dispatcher = install_event_systems(simulation, rebel_events(), Catalog::engine());
        simulation.tick();
        CHECK(rebel_occurrences(*dispatcher).empty());
        const auto* receipt = pat::test::army::pending_battle(simulation);
        REQUIRE(receipt);
        REQUIRE(receipt->report);
        const auto report = *receipt->report;
        REQUIRE(report.winner_side == 0);
        REQUIRE(army_size(report.sides[1].losses) > 0);
        REQUIRE(army_size(report.sides[1].comp_before) - army_size(report.sides[1].losses) < minimum);
        REQUIRE(simulation.tick().internal_commands.rejected == 0);
        CHECK_FALSE(simulation.world().find_army(rebel));
        const auto occurrences = rebel_occurrences(*dispatcher);
        REQUIRE(occurrences.size() == 1);
        CHECK(occurrences[0].roots[0] == Scope::make(ScopeKind::Province, 0));
        CHECK(occurrences[0].provided[0] == Scope::make(ScopeKind::Dynasty, 0));
        CHECK(occurrences[0].param == static_cast<std::int32_t>(army_size(report.sides[1].losses) * 1000 /
                                                                army_size(report.sides[1].comp_before)));
        CHECK(dispatcher->launches().size() == 1);
        simulation.tick();
        CHECK(rebel_occurrences(*dispatcher).empty());
    }

    TEST_CASE("invalid side records never hide later valid command boundaries") {
        MovementFixture f;
        CommandLog log;
        const auto append = [&](Rejection outcome, Command command) {
            log.append({f.world.today(), CommandSource::Internal, outcome, command});
        };
        append(Rejection::UnknownEntity, {{}, cmd::DisbandArmy{9999, cmd::ArmyDisbandReason::Defeated}});
        append(Rejection::None, {{}, cmd::DisbandArmy{1, cmd::ArmyDisbandReason::Expired}});
        append(Rejection::None, {{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Pay, {}}});
        append(Rejection::None, {{}, cmd::ResolveBattle{}});
        append(Rejection::None, {{}, cmd::DisbandArmy{1, cmd::ArmyDisbandReason::Dissolved}});
        const std::array changes{RebelEndChange{0, ProvinceId(0), {}, 1000, true},
                                 RebelEndChange{1, ProvinceId(0), {}, 1000, true},
                                 RebelEndChange{2, ProvinceId(0), {}, 1000, true},
                                 RebelEndChange{3, ProvinceId(0), {}, 1000, true},
                                 RebelEndChange{4, {}, {}, 1000, true},
                                 RebelEndChange{4, ProvinceId(999), {}, 1000, true},
                                 RebelEndChange{4, ProvinceId(0), DynastyId(999), 1000, true},
                                 RebelEndChange{4, ProvinceId(0), {}, 1001, true},
                                 RebelEndChange{4, ProvinceId(1), {}, 0, false},
                                 RebelEndChange{4, ProvinceId(2), DynastyId(0), 750, true}};
        Dispatcher dispatcher(rebel_events(), Catalog::engine());
        dispatch(dispatcher, f.world, log.entries(), changes);
        const auto occurrences = rebel_occurrences(dispatcher);
        REQUIRE(occurrences.size() == 2);
        CHECK(occurrences[0].roots[0] == Scope::make(ScopeKind::Province, 1));
        CHECK(occurrences[0].param == 0);
        CHECK(occurrences[1].roots[0] == Scope::make(ScopeKind::Province, 2));
        CHECK(occurrences[1].provided[0] == Scope::make(ScopeKind::Dynasty, 0));
        CHECK(occurrences[1].param == 750);
    }
}
