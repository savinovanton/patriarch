#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "army_battle_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;

using pat::test::army::add_rebels;
using pat::test::army::install_battle;
using pat::test::army::pending_battle;

void check_same_continuation(const Simulation& a, const Simulation& b) {
    CHECK(a.world().compute_hash() == b.world().compute_hash());
    CHECK(a.world().army().battle_log == b.world().army().battle_log);
    CHECK(std::ranges::equal(a.pending_internal(), b.pending_internal()));
}

}  // namespace

TEST_SUITE("army battle continuation") {
    TEST_CASE("one contested evening queues one complete receipt and draws exactly once") {
        MovementFixture fixture;
        const auto rebel = add_rebels(fixture, ProvinceId(0));
        const auto before = fixture.world.army();
        auto expected_rng = fixture.world.rng();
        const auto draw = expected_rng.stream("army.battle").next_u64();
        Simulation simulation(fixture.world, fixture.config);
        install_battle(simulation);
        const auto& evening = simulation.tick();
        CHECK(std::ranges::any_of(evening.systems, [](const SystemRun& system) {
            return system.name == "army.battle" && system.cadence == Cadence::Daily && system.ran;
        }));
        REQUIRE(simulation.pending_internal().size() == 1);
        const auto* pending = pending_battle(simulation);
        REQUIRE(pending);
        REQUIRE(pending->report);
        const auto report = *pending->report;
        CHECK_FALSE(simulation.pending_internal().front().actor.valid());
        CHECK(report.kind == BattleKind::Field);
        CHECK(report.seq == 1);
        CHECK(report.date == simulation.world().today());
        CHECK(report.province == ProvinceId(0));
        CHECK(report.roll == draw % 1000);
        CHECK(report.sides[0].army != report.sides[1].army);
        CHECK((report.sides[0].army == fixture.id || report.sides[0].army == rebel));
        CHECK((report.sides[1].army == fixture.id || report.sides[1].army == rebel));
        CHECK(hostile({report.sides[0].owner_kind, report.sides[0].owner},
                      {report.sides[1].owner_kind, report.sides[1].owner}));
        CHECK(hostile({report.sides[1].owner_kind, report.sides[1].owner},
                      {report.sides[0].owner_kind, report.sides[0].owner}));
        const auto& attacker = *fixture.world.find_army(report.sides[0].army);
        const auto& defender = *fixture.world.find_army(report.sides[1].army);
        const auto& routes = *fixture.config.army_routes;
        auto expected =
            resolve_battle(*fixture.config.army_rules,
                           attacker,
                           defender,
                           {},
                           draw,
                           {routes.retreat_to(fixture.world, *fixture.config.army_rules, attacker),
                            routes.retreat_to(fixture.world, *fixture.config.army_rules, defender)});
        expected.seq = 1;
        expected.date = simulation.world().today();
        expected.province = ProvinceId(0);
        CHECK(report == expected);
        CHECK(simulation.world().army() == before);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        CHECK(simulation.command_log().size() == 0);
        const auto& applied = simulation.tick();
        CHECK(applied.internal_commands.applied == 1);
        CHECK(applied.internal_commands.rejected == 0);
        REQUIRE(simulation.world().army().battle_log.size() == 1);
        CHECK(simulation.world().army().battle_log.front() == report);
        CHECK(simulation.world().rng().save() == expected_rng.save());
        for (std::size_t i = 0; i < report.sides.size(); ++i) {
            const auto& side = report.sides[i];
            const auto* row = simulation.world().find_army(side.army);
            REQUIRE(row);
            for (std::size_t branch = 0; branch < kBranchCount; ++branch)
                CHECK(row->comp[branch] == side.comp_before[branch] - side.losses[branch]);
            CHECK(row->morale_x100 == side.morale_after);
            CHECK(row->battles == 1);
            CHECK(row->wins == (i == report.winner_side ? 1 : 0));
            CHECK(row->experience == (i == report.winner_side
                                          ? fixture.config.army_rules->battle_experience_winner
                                          : fixture.config.army_rules->battle_experience_loser));
        }
        CHECK(simulation.world().check_invariants().empty());
        CHECK(check_army_invariants(simulation.world(), *fixture.config.army_rules, &routes).empty());
    }

    TEST_CASE("an arriving attacker retreats to its origin ahead of a richer safe neighbor") {
        MovementFixture fixture;
        const auto rebel = add_rebels(fixture, ProvinceId(1), 10'000);
        pat::test::army::decisive(fixture);
        (void)fixture.world.set_group_size(ProvinceId(2), economy::Group::Townsfolk, 100'000);
        Simulation simulation(fixture.world, fixture.config);
        install_battle(simulation);
        REQUIRE(simulation.submit(fixture.move(3)));
        simulation.run_days(7);
        REQUIRE(simulation.world().find_army(fixture.id)->province == ProvinceId(1));
        const auto* pending = pending_battle(simulation);
        REQUIRE(pending);
        REQUIRE(pending->report);
        const auto report = *pending->report;
        CHECK(report.sides[0].army == fixture.id);
        CHECK(report.sides[1].army == rebel);
        CHECK(report.winner_side == 1);
        CHECK(report.retreat_to == ProvinceId(0));
        CHECK(simulation.world().army().orders.empty());
        const auto& applied = simulation.tick();
        CHECK(applied.internal_commands.rejected == 0);
        const auto* defeated = simulation.world().find_army(fixture.id);
        REQUIRE(defeated);
        CHECK(defeated->province == ProvinceId(1));
        CHECK(defeated->pos_kind == PosKind::OnEdge);
        CHECK(defeated->to == ProvinceId(0));
        CHECK(defeated->arrive_on > simulation.world().today());
        CHECK(simulation.world().find_army(rebel)->pos_kind == PosKind::InProvince);
        CHECK(simulation.world().army_index().contested.empty());
        REQUIRE(simulation.world().army().battle_log.size() == 1);
        CHECK(simulation.world().army().battle_log.front() == report);
    }

    TEST_CASE("saves before pending and applied battle reproduce reports queues and the complete replay") {
        for (const int phase : {0, 1, 2}) {
            CAPTURE(phase);
            MovementFixture fixture;
            (void)add_rebels(fixture, ProvinceId(0));
            Simulation simulation(fixture.world, fixture.config);
            install_battle(simulation);
            ReplayRecorder recorder(7, 655, fixture.world.today(), 1);
            for (int day = 0; day < phase; ++day) {
                simulation.tick();
                recorder.after_tick(simulation);
            }
            if (phase == 0) {
                CHECK(simulation.pending_internal().empty());
                CHECK(simulation.world().army().battle_log.empty());
            } else if (phase == 1) {
                REQUIRE(pending_battle(simulation));
                CHECK(simulation.world().army().battle_log.empty());
            } else {
                REQUIRE(simulation.world().army().battle_log.size() == 1);
                CHECK_FALSE(pending_battle(simulation));
            }
            auto saved = deserialize_save(serialize_save(simulation.world(), simulation.pending_internal()),
                                          nullptr,
                                          fixture.config.army_routes.get());
            REQUIRE(saved);
            Simulation resumed(fixture.world, fixture.config);
            install_battle(resumed);
            resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
            check_same_continuation(simulation, resumed);
            const auto offset = simulation.command_log().size();
            for (int day = 0; day < 12; ++day) {
                simulation.tick();
                resumed.tick();
                recorder.after_tick(simulation);
                check_same_continuation(simulation, resumed);
            }
            CHECK(std::ranges::equal(resumed.command_log().entries(),
                                     simulation.command_log().entries().subspan(offset)));
            const auto replay = deserialize_replay(serialize_replay(recorder.finish(simulation)));
            REQUIRE(replay);
            Simulation playback(fixture.world, fixture.config);
            install_battle(playback);
            const auto result = play_replay(playback, replay.value());
            CHECK(result.ok);
            check_same_continuation(simulation, playback);
            CHECK(playback.command_log() == simulation.command_log());
            REQUIRE(playback.world().army().battle_log.size() == 1);
        }
    }

    TEST_CASE(
        "same evening supply excludes retreating or dissolved armies and its active batch is accepted") {
        for (const bool dissolve : {false, true}) {
            CAPTURE(dissolve);
            MovementFixture fixture;
            (void)add_rebels(fixture, ProvinceId(0));
            for (const auto group :
                 {economy::Group::Peasants, economy::Group::Townsfolk, economy::Group::Cossacks})
                (void)fixture.world.set_group_size(ProvinceId(0), group, 0);
            if (dissolve) {
                auto rules = std::make_shared<ArmyRules>(*fixture.config.army_rules);
                rules->battle_loss_loser = 1000;
                rules->battle_max_loss = 1000;
                fixture.config.army_rules = std::move(rules);
            }
            Simulation simulation(fixture.world, fixture.config);
            install_battle(simulation, true);
            simulation.tick();
            const auto* pending = pending_battle(simulation);
            REQUIRE(pending);
            REQUIRE(pending->report);
            const auto report = *pending->report;
            const auto winner = report.sides[report.winner_side].army;
            const auto loser = report.sides[1 - report.winner_side].army;
            bool supplied_winner = false;
            for (const auto& command : simulation.pending_internal()) {
                const auto* supply = std::get_if<cmd::ApplyArmyAttrition>(&command.payload);
                if (!supply)
                    continue;
                CHECK(supply->reason == cmd::AttritionReason::Supply);
                for (const auto& entry : supply->entries) {
                    CHECK(entry.army != loser);
                    CHECK(entry.army == winner);
                    supplied_winner = supplied_winner || entry.army == winner;
                }
            }
            REQUIRE(supplied_winner);
            const auto& applied = simulation.tick();
            CHECK(applied.internal_commands.applied >= 2);
            CHECK(applied.internal_commands.rejected == 0);
            REQUIRE(simulation.world().find_army(winner));
            CHECK(simulation.world().find_army(winner)->pos_kind == PosKind::InProvince);
            if (dissolve) {
                CHECK_FALSE(simulation.world().find_army(loser));
            } else {
                REQUIRE(simulation.world().find_army(loser));
                CHECK(simulation.world().find_army(loser)->pos_kind == PosKind::OnEdge);
            }
            REQUIRE(simulation.world().army().battle_log.size() == 1);
            CHECK(simulation.world().army().battle_log.front() == report);
            CHECK(std::ranges::all_of(simulation.command_log().entries(), [](const LoggedCommand& entry) {
                return entry.outcome == Rejection::None;
            }));
        }
    }

    TEST_CASE("peaceful crown and houses never create a battle stream or queue a receipt") {
        for (const auto owner_kind : {OwnerKind::Crown, OwnerKind::Dynasty}) {
            MovementFixture fixture;
            auto friend_army = *fixture.world.find_army(fixture.id);
            friend_army.owner_kind = owner_kind;
            friend_army.owner = owner_kind == OwnerKind::Dynasty ? DynastyId(1) : DynastyId{};
            REQUIRE(fixture.world.create_army(friend_army));
            const auto rng = fixture.world.rng().save();
            Simulation simulation(fixture.world, fixture.config);
            install_battle(simulation);
            simulation.run_days(3);
            CHECK(simulation.world().army_index().contested.empty());
            CHECK(simulation.world().army().battle_log.empty());
            CHECK(simulation.pending_internal().empty());
            CHECK(simulation.command_log().size() == 0);
            CHECK(simulation.world().rng().save() == rng);
        }
    }
}
