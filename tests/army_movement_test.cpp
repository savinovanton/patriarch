#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "army_route_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

using pat::test::army::MovementFixture;

void install_movement(Simulation& simulation) {
    install_army_muster_system(simulation);
    install_army_movement_system(simulation);
}

void has_denial(const Denials& denials, ArmyDenial code) {
    CHECK(std::ranges::any_of(denials, [code](const Denial& denial) { return denial.code == code; }));
}

}  // namespace

TEST_SUITE("army movement") {
    TEST_CASE("movement wire tags roundtrip every step kind and reject truncated bodies") {
        const Date arrival = Date::from_ymd(1703, 7, 7);
        const std::vector<Command> commands{
            {DynastyId(0), cmd::OrderMove{7, ProvinceId(3), 1}},
            {{}, cmd::StepArmy{7, cmd::ArmyStepKind::Depart, ProvinceId(1), arrival, 8900}},
            {{}, cmd::StepArmy{7, cmd::ArmyStepKind::Arrive, ProvinceId(1), arrival, 8400}},
            {{}, cmd::StepArmy{7, cmd::ArmyStepKind::Ready, {}, kNoDate, 7300}},
            {{}, cmd::StepArmy{7, cmd::ArmyStepKind::RestEnd, {}, kNoDate, 6400}}};
        CommandLog log;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            CHECK(static_cast<std::uint16_t>(type_of(commands[i])) == (i == 0 ? 181 : 185));
            CHECK(to_string(type_of(commands[i])) == (i == 0 ? "OrderMove" : "StepArmy"));
            pat::core::ByteWriter out;
            write_command(out, commands[i]);
            pat::core::ByteReader input(out.data());
            Command decoded;
            REQUIRE(read_command(input, decoded));
            CHECK(decoded == commands[i]);
            CHECK(input.at_end());
            for (std::size_t n = 0; n < out.data().size(); ++n) {
                pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(n));
                CHECK_FALSE(read_command(truncated, decoded));
            }
            log.append({arrival, CommandSource::Internal, Rejection::None, commands[i]});
        }
        const auto decoded = CommandLog::deserialize(log.serialize());
        REQUIRE(decoded);
        CHECK(decoded.value() == log);
        MovementFixture fixture;
        const auto saved = deserialize_save(serialize_save(fixture.world, commands));
        REQUIRE(saved);
        CHECK(saved.value().pending_internal == commands);
    }

    TEST_CASE("step injection requires an internal source and a system actor") {
        MovementFixture fixture;
        auto row = *fixture.world.find_army(fixture.id);
        row.flags = kArmyTraining;
        row.ready_on = fixture.world.today();
        REQUIRE(fixture.world.update_army(row));
        const auto hash = fixture.world.compute_hash();
        CommandLog log;
        const Command system{
            {}, cmd::StepArmy{fixture.id, cmd::ArmyStepKind::Ready, {}, kNoDate, row.supply_x100}};
        const Command house{DynastyId(0), system.payload};
        for (const auto& command : {system, house}) {
            CHECK(process_commands(
                      fixture.world, {&command, 1}, CommandSource::External, log, fixture.content())
                      .rejected == 1);
            CHECK(fixture.world.compute_hash() == hash);
            CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
        }
        CHECK(process_commands(fixture.world, {&house, 1}, CommandSource::Internal, log, fixture.content())
                  .rejected == 1);
        CHECK(fixture.world.compute_hash() == hash);
        CHECK(process_commands(fixture.world, {&system, 1}, CommandSource::Internal, log, fixture.content())
                  .applied == 1);
        CHECK(fixture.world.find_army(fixture.id)->supply_x100 == 9000);
    }

    TEST_CASE("move denials are pure and cover ownership, arguments, state and routes") {
        MovementFixture fixture;
        const auto& rules = *fixture.config.army_rules;
        const auto* routes = fixture.config.army_routes.get();
        const auto check = [&](DynastyId actor, const cmd::OrderMove& command) {
            const auto before = fixture.world.compute_hash();
            auto result = check_move(fixture.world, rules, routes, actor, command);
            CHECK(fixture.world.compute_hash() == before);
            return result;
        };
        CHECK(check(DynastyId(0), {fixture.id, ProvinceId(1)}).empty());
        has_denial(check(DynastyId(1), {fixture.id, ProvinceId(1)}), ArmyDenial::NotOwner);
        has_denial(check(DynastyId(0), {999, ProvinceId(1)}), ArmyDenial::UnknownArmy);
        has_denial(check(DynastyId(0), {fixture.id, ProvinceId(99)}), ArmyDenial::UnknownProvince);
        has_denial(check(DynastyId(0), {fixture.id, ProvinceId(1), 2}), ArmyDenial::BadArgument);
        has_denial(check(DynastyId(0), {fixture.id, ProvinceId(4)}), ArmyDenial::NoPath);
        has_denial(check_move(fixture.world, rules, nullptr, DynastyId(0), {fixture.id, ProvinceId(1)}),
                   ArmyDenial::NoPath);
        World disabled(fixture.world.today(), 7);
        has_denial(check_move(disabled, rules, routes, DynastyId(0), {fixture.id, ProvinceId(1)}),
                   ArmyDenial::ArmyOff);
        fixture.world.set_province_owner(ProvinceId(1), DynastyId(1));
        has_denial(check(DynastyId(0), {fixture.id, ProvinceId(1)}), ArmyDenial::ForeignTerritory);
        fixture.world.set_province_owner(ProvinceId(1), DynastyId(0));
        for (const auto& [flag, denial] : {std::pair{kArmyTraining, ArmyDenial::Training},
                                           std::pair{kArmyResting, ArmyDenial::Resting},
                                           std::pair{kArmyUnreliable, ArmyDenial::Unreliable}}) {
            auto row = *fixture.world.find_army(fixture.id);
            row.flags = flag;
            row.ready_on = flag == kArmyUnreliable ? kNoDate : fixture.world.today() + 2;
            REQUIRE(fixture.world.update_army(row));
            has_denial(check(DynastyId(0), {fixture.id, ProvinceId(1)}), denial);
        }
    }

    TEST_CASE("plain 120km takes six July days and eleven April days with daily supply drain") {
        for (const auto& [month, duration] : {std::pair{7, 6}, std::pair{4, 11}}) {
            MovementFixture fixture(Date::from_ymd(1703, month, 1));
            Simulation simulation(fixture.world, fixture.config);
            install_movement(simulation);
            REQUIRE(simulation.submit(fixture.move(1)));
            simulation.tick();
            const auto departure = simulation.world().today();
            const auto* row = simulation.world().find_army(fixture.id);
            REQUIRE(row);
            CHECK(row->pos_kind == PosKind::OnEdge);
            CHECK(row->province == ProvinceId(0));
            CHECK(row->to == ProvinceId(1));
            CHECK(row->arrive_on == departure + duration);
            CHECK(row->supply_x100 == 9000);
            for (int day = 1; day <= duration; ++day) {
                simulation.tick();
                row = simulation.world().find_army(fixture.id);
                REQUIRE(row);
                CHECK(row->supply_x100 == 9000 - 100 * day);
                CHECK(simulation.world().today() == departure + day);
                CHECK(row->pos_kind == (day == duration ? PosKind::InProvince : PosKind::OnEdge));
            }
            CHECK(row->province == ProvinceId(1));
            CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);
            simulation.tick();
            CHECK(simulation.world().find_army(fixture.id)->supply_x100 == 9000 - 100 * duration);
        }
    }

    TEST_CASE("edge endpoint cancellation never teleports and replacement continues at arrival") {
        for (bool cancel : {false, true}) {
            MovementFixture fixture;
            Simulation simulation(fixture.world, fixture.config);
            install_movement(simulation);
            REQUIRE(simulation.submit(fixture.move(3)));
            simulation.tick();
            const auto arrival = simulation.world().find_army(fixture.id)->arrive_on;
            REQUIRE(simulation.submit(fixture.move(cancel ? 1 : 2)));
            simulation.tick();
            const auto* row = simulation.world().find_army(fixture.id);
            CHECK(row->pos_kind == PosKind::OnEdge);
            CHECK(row->province == ProvinceId(0));
            CHECK(row->to == ProvinceId(1));
            CHECK(row->arrive_on == arrival);
            while (simulation.world().today() < arrival)
                simulation.tick();
            row = simulation.world().find_army(fixture.id);
            CHECK(row->province == ProvinceId(1));
            CHECK(row->pos_kind == (cancel ? PosKind::InProvince : PosKind::OnEdge));
            if (cancel) {
                CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);
            } else {
                CHECK(row->to == ProvinceId(2));
                CHECK(row->arrive_on == arrival + 6);
            }
            CHECK(row->supply_x100 == 8400);
        }
    }

    TEST_CASE("append retains three goals and rejects the fourth without mutation") {
        MovementFixture fixture;
        Simulation simulation(fixture.world, fixture.config);
        install_movement(simulation);
        REQUIRE(simulation.submit(fixture.move(1)));
        REQUIRE(simulation.submit(fixture.move(2, 1)));
        REQUIRE(simulation.submit(fixture.move(3, 1)));
        simulation.tick();
        const auto departure = simulation.world().today();
        const auto* orders = simulation.world().find_army_orders(fixture.id);
        REQUIRE(orders);
        REQUIRE(orders->count == 3);
        for (std::uint32_t i = 0; i < 3; ++i)
            CHECK(orders->items[i].target == ProvinceId(i + 1));
        auto current = simulation.world();
        const auto hash = current.compute_hash();
        const auto command = fixture.move(0, 1);
        CommandLog log;
        CHECK(process_commands(current, {&command, 1}, CommandSource::External, log, fixture.content())
                  .rejected == 1);
        CHECK(current.compute_hash() == hash);
        while (simulation.world().today() < departure + 18)
            simulation.tick();
        const auto* row = simulation.world().find_army(fixture.id);
        CHECK(row->province == ProvinceId(3));
        CHECK(row->pos_kind == PosKind::InProvince);
        CHECK(row->supply_x100 == 7200);
        CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);
    }

    TEST_CASE("arrival is applied before an external order on the terminal boundary") {
        MovementFixture fixture;
        Simulation simulation(fixture.world, fixture.config);
        install_movement(simulation);
        REQUIRE(simulation.submit(fixture.move(1)));
        simulation.tick();
        const auto arrival = simulation.world().find_army(fixture.id)->arrive_on;
        while (simulation.world().today() < arrival - 1)
            simulation.tick();
        const auto offset = simulation.command_log().size();
        REQUIRE(simulation.submit(fixture.move(0)));
        simulation.tick();
        const auto* row = simulation.world().find_army(fixture.id);
        CHECK(row->province == ProvinceId(1));
        CHECK(row->to == ProvinceId(0));
        CHECK(row->pos_kind == PosKind::OnEdge);
        CHECK(row->arrive_on == arrival + 6);
        const auto entries = simulation.command_log().entries().subspan(offset);
        REQUIRE(entries.size() >= 2);
        CHECK(entries.front().source == CommandSource::Internal);
        REQUIRE(std::holds_alternative<cmd::StepArmy>(entries.front().command.payload));
        CHECK(std::get<cmd::StepArmy>(entries.front().command.payload).kind == cmd::ArmyStepKind::Arrive);
        CHECK(entries.back().source == CommandSource::External);
        CHECK(entries.back().outcome == Rejection::None);
        CHECK(row->supply_x100 == 8400);
    }

    TEST_CASE("ready and rest transitions are queued once and preserve supply") {
        for (const auto& [flag, kind] : {std::pair{kArmyTraining, cmd::ArmyStepKind::Ready},
                                         std::pair{kArmyResting, cmd::ArmyStepKind::RestEnd}}) {
            MovementFixture fixture;
            auto row = *fixture.world.find_army(fixture.id);
            row.flags = flag;
            row.ready_on = fixture.world.today() + 1;
            row.quality = 30;
            row.supply_x100 = 6300;
            REQUIRE(fixture.world.update_army(row));
            Simulation simulation(fixture.world, fixture.config);
            install_movement(simulation);
            simulation.tick();
            REQUIRE(simulation.pending_internal().size() == 1);
            CHECK(std::get<cmd::StepArmy>(simulation.pending_internal().front().payload).kind == kind);
            CHECK(simulation.world().find_army(fixture.id)->flags == flag);
            REQUIRE(simulation.submit(fixture.move(1)));
            simulation.tick();
            row = *simulation.world().find_army(fixture.id);
            CHECK((row.flags & flag) == 0);
            CHECK(row.ready_on == kNoDate);
            CHECK(row.supply_x100 == 6300);
            CHECK(row.pos_kind == PosKind::OnEdge);
            CHECK(simulation.command_log().entries().front().source == CommandSource::Internal);
            CHECK(std::get<cmd::StepArmy>(simulation.command_log().entries().front().command.payload).kind ==
                  kind);
        }
    }

    TEST_CASE("mid-edge save retains pending step and reproduces continuation and complete replay log") {
        MovementFixture fixture;
        Simulation simulation(fixture.world, fixture.config);
        install_movement(simulation);
        ReplayRecorder recorder(7, 653, fixture.world.today(), 1);
        REQUIRE(simulation.submit(fixture.move(2)));
        for (int day = 0; day < 3; ++day) {
            simulation.tick();
            recorder.after_tick(simulation);
        }
        REQUIRE(simulation.world().find_army(fixture.id)->pos_kind == PosKind::OnEdge);
        REQUIRE_FALSE(simulation.pending_internal().empty());
        auto saved = deserialize_save(serialize_save(simulation.world(), simulation.pending_internal()),
                                      nullptr,
                                      fixture.config.army_routes.get());
        REQUIRE(saved);
        CHECK(saved.value().world.compute_hash() == simulation.world().compute_hash());
        CHECK(std::ranges::equal(saved.value().pending_internal, simulation.pending_internal()));
        Simulation resumed(fixture.world, fixture.config);
        install_movement(resumed);
        resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
        const auto log_offset = simulation.command_log().size();
        for (int day = 0; day < 12; ++day) {
            simulation.tick();
            resumed.tick();
            recorder.after_tick(simulation);
            CHECK(resumed.world().compute_hash() == simulation.world().compute_hash());
            CHECK(std::ranges::equal(resumed.pending_internal(), simulation.pending_internal()));
        }
        CHECK(std::ranges::equal(resumed.command_log().entries(),
                                 simulation.command_log().entries().subspan(log_offset)));
        const auto replay = deserialize_replay(serialize_replay(recorder.finish(simulation)));
        REQUIRE(replay);
        Simulation playback(fixture.world, fixture.config);
        install_movement(playback);
        const auto result = play_replay(playback, replay.value());
        CHECK(result.ok);
        CHECK(playback.world().compute_hash() == simulation.world().compute_hash());
        CHECK(playback.command_log() == simulation.command_log());
    }

    TEST_CASE("adjacency is checked for current edges and every leg of a saved route") {
        MovementFixture s;
        const auto& routes = *s.config.army_routes;
        const auto& rules = *s.config.army_rules;
        const auto invalid = [&] {
            CHECK(s.world.check_invariants().empty());
            CHECK_FALSE(check_army_invariants(s.world, rules, &routes).empty());
            const auto bytes = serialize_save(s.world, {});
            CHECK_FALSE(deserialize_save(bytes, nullptr, &routes));
        };
        SUBCASE("a real province is not necessarily adjacent") {
            REQUIRE(s.world.march_army(s.id, ProvinceId(2), s.world.today() + 4));
            invalid();
        }
        SUBCASE("a nonadjacent cached step cannot skip the intermediate province") {
            Orders queue;
            queue.army = s.id;
            queue.items[0] = {OrderKind::Move, ProvinceId(3)};
            queue.count = 1;
            queue.path[0] = 1;
            queue.path[1] = 3;
            queue.path_len = 2;
            REQUIRE(s.world.set_army_orders(queue));
            invalid();
        }
        SUBCASE("the cursor must match the edge being traversed") {
            REQUIRE(s.world.march_army(s.id, ProvinceId(1), s.world.today() + 4));
            Orders queue;
            queue.army = s.id;
            queue.items[0] = {OrderKind::Move, ProvinceId(2)};
            queue.count = 1;
            queue.path[0] = 1;
            queue.path[1] = 2;
            queue.path_len = queue.path_pos = 2;
            REQUIRE(s.world.set_army_orders(queue));
            invalid();
        }
    }

    TEST_CASE("movement never enters a newly closed province and reroutes behind a closed next step") {
        for (const auto map : {MovementFixture::Map::Short, MovementFixture::Map::Detour}) {
            MovementFixture s(Date::from_ymd(1703, 7, 1), map);
            Simulation sim(s.world, s.config);
            install_movement(sim);
            REQUIRE(sim.submit(s.move(3)));
            sim.run_days(3);
            auto world = sim.world();
            REQUIRE(world.find_army_orders(s.id)->path[1] == 2);
            world.set_province_owner(ProvinceId(2), DynastyId(1));
            const auto pending = sim.pending_internal();
            sim.restore_state(std::move(world), {pending.begin(), pending.end()});
            sim.run_days(4);
            const auto* row = sim.world().find_army(s.id);
            REQUIRE(row);
            CHECK(row->province == ProvinceId(1));
            if (map == MovementFixture::Map::Short) {
                CHECK(row->pos_kind == PosKind::InProvince);
                CHECK_FALSE(sim.world().find_army_orders(s.id));
            } else {
                CHECK(row->pos_kind == PosKind::OnEdge);
                CHECK(row->to == ProvinceId(4));
                sim.run_days(14);
                CHECK(sim.world().find_army(s.id)->province == ProvinceId(3));
                CHECK_FALSE(sim.world().find_army_orders(s.id));
            }
        }
    }

    TEST_CASE("orders replaced before an arrival use the live route on that same boundary") {
        for (const auto original : {1U, 2U}) {
            MovementFixture s(Date::from_ymd(1703, 7, 1));
            Simulation sim(s.world, s.config);
            install_movement(sim);
            REQUIRE(sim.submit(s.move(original)));
            sim.run_days(6);
            const auto due = sim.pending_internal();
            REQUIRE(due.size() == 1);
            REQUIRE(std::get<cmd::StepArmy>(due.front().payload).kind == cmd::ArmyStepKind::Arrive);
            // An earlier system replaces the destination after the last daily pass.
            std::vector<Command> pending{s.move(0)};
            pending.insert(pending.end(), due.begin(), due.end());
            sim.restore_state(sim.world(), std::move(pending));
            const auto preview = sim.order_snapshot();
            const auto& day = sim.tick();
            CHECK(day.internal_commands.applied == 3);
            CHECK(day.internal_commands.rejected == 0);
            const auto* row = sim.world().find_army(s.id);
            REQUIRE(row);
            REQUIRE(preview->find_army(s.id));
            CHECK(*row == *preview->find_army(s.id));
            CHECK(row->pos_kind == PosKind::OnEdge);
            CHECK(row->province == ProvinceId(1));
            CHECK(row->to == ProvinceId(0));
            CHECK(row->supply_x100 == 8400);
            CHECK(row->arrive_on == sim.world().today() + 6);
            sim.run_days(6);
            CHECK(sim.world().find_army(s.id)->province == ProvinceId(0));
            CHECK_FALSE(sim.world().find_army_orders(s.id));
        }
    }

    TEST_CASE("a contested arrival stops both sides before either can start a second leg") {
        MovementFixture s;
        Army enemy = *s.world.find_army(s.id);
        enemy.owner_kind = OwnerKind::Rebels;
        enemy.owner = {};
        enemy.tag = ArmyTag::Insurgents;
        enemy.home = enemy.province = ProvinceId(2);
        const auto rebel = s.world.create_army(enemy);
        REQUIRE(rebel);
        Simulation sim(s.world, s.config);
        install_movement(sim);
        sim.restore_state(s.world, {{{}, cmd::OrderMove{*rebel, ProvinceId(0)}}});
        REQUIRE(sim.submit(s.move(3)));
        sim.run_days(7);
        const auto& world = sim.world();
        CHECK(world.army_index().moving.empty());
        const std::vector<ProvinceId> fought{ProvinceId(1)};
        CHECK(world.army_index().contested == fought);
        CHECK(world.armies_in(ProvinceId(1)).size() == 2);
        CHECK(world.army().orders.empty());
        CHECK(world.check_invariants().empty());
        CHECK(std::ranges::all_of(sim.command_log().entries(), [](const LoggedCommand& entry) {
            return entry.outcome == Rejection::None;
        }));
    }

    TEST_CASE("a long march crosses the 24 step cache without a day lost or a repeated order") {
        MovementFixture s(Date::from_ymd(1703, 7, 1), MovementFixture::Map::Long);
        Simulation sim(s.world, s.config);
        install_movement(sim);
        REQUIRE(sim.submit(s.move(30)));
        for (std::uint32_t step = 0; step <= 30; ++step) {
            sim.tick();
            const auto& world = sim.world();
            const auto* row = world.find_army(s.id);
            REQUIRE(row);
            CHECK(row->province == ProvinceId(step));
            CHECK(row->supply_x100 == 9000 - static_cast<int>(step) * 100);
            CHECK(s.config.army_routes->state_problem(world) == nullptr);
        }
        CHECK(sim.world().army_index().moving.empty());
        CHECK(sim.world().army().orders.empty());
    }
}
