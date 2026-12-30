#include "pat/sim/army/systems.hpp"
#include "pat/sim/replay.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <variant>
#include <vector>

#include "army_siege_fixture.hpp"
#include "economy_fixture.hpp"
#include "state_sections_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::army;
using pat::test::army::MovementFixture;
using pat::test::army::SiegeScene;

// Every branch, including playback, uses the production military registration order.
Simulation military_sim(const MovementFixture& fixture) {
    Simulation simulation(fixture.world, fixture.config);
    economy::install_economy_systems(simulation,
                                     pat::test::frozen_admin_rules(),
                                     nullptr,
                                     {make_army_expense_source(fixture.config.army_rules)});
    install_army_systems(simulation);
    return simulation;
}

void recorded_tick(Simulation& simulation, ReplayRecorder& recorder) {
    const auto result = simulation.tick();
    REQUIRE(result.internal_commands.rejected == 0);
    REQUIRE(result.external_commands.rejected == 0);
    recorder.after_tick(simulation);
}

void continue_and_replay(Simulation& original,
                         const MovementFixture& fixture,
                         ReplayRecorder& recorder,
                         int days) {
    REQUIRE_FALSE(original.pending_internal().empty());
    auto saved = deserialize_save(serialize_save(original.world(), original.pending_internal()),
                                  nullptr,
                                  fixture.config.army_routes.get());
    REQUIRE(saved.has_value());
    CHECK(saved.value().summary.army_hash == fixture.config.army_rules->hash());
    CHECK(pat::test::state_bytes(saved.value().world) == pat::test::state_bytes(original.world()));
    CHECK(std::ranges::equal(saved.value().pending_internal, original.pending_internal()));

    auto resumed = military_sim(fixture);
    resumed.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    const auto offset = original.command_log().size();
    for (int day = 0; day < days; ++day) {
        recorded_tick(original, recorder);
        const auto result = resumed.tick();
        REQUIRE(result.internal_commands.rejected == 0);
        CHECK(resumed.world().compute_hash() == original.world().compute_hash());
        CHECK(pat::test::state_bytes(resumed.world()) == pat::test::state_bytes(original.world()));
        CHECK(std::ranges::equal(resumed.pending_internal(), original.pending_internal()));
    }
    CHECK(std::ranges::equal(resumed.command_log().entries(),
                             original.command_log().entries().subspan(offset)));
    CHECK(resumed.world().check_invariants().empty());

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(original)));
    REQUIRE(replay.has_value());
    auto playback = military_sim(fixture);
    const auto result = play_replay(playback, replay.value());
    REQUIRE_MESSAGE(result.ok, result.error);
    CHECK(playback.world().compute_hash() == original.world().compute_hash());
    CHECK(pat::test::state_bytes(playback.world()) == pat::test::state_bytes(original.world()));
    CHECK(std::ranges::equal(playback.pending_internal(), original.pending_internal()));
    CHECK(playback.command_log() == original.command_log());
}

}  // namespace

TEST_CASE("army campaign continuation: production systems finish a saved march and replay its order") {
    MovementFixture fixture;
    auto simulation = military_sim(fixture);
    ReplayRecorder recorder(7, 666, fixture.world.today(), 1);
    REQUIRE(simulation.submit(fixture.move(1)));
    for (int day = 0; day < 3; ++day)
        recorded_tick(simulation, recorder);
    const auto* marching = simulation.world().find_army(fixture.id);
    REQUIRE(marching != nullptr);
    REQUIRE(marching->pos_kind == PosKind::OnEdge);
    const auto remaining = marching->arrive_on - simulation.world().today();
    REQUIRE(remaining > 0);
    continue_and_replay(simulation, fixture, recorder, remaining + 1);
    const auto* arrived = simulation.world().find_army(fixture.id);
    REQUIRE(arrived != nullptr);
    CHECK(arrived->pos_kind == PosKind::InProvince);
    CHECK(arrived->province == ProvinceId(1));
    CHECK(simulation.world().find_army_orders(fixture.id) == nullptr);
}

TEST_CASE("army campaign continuation: production systems commit the saved battle receipt exactly once") {
    MovementFixture fixture;
    const auto rebel = pat::test::army::add_rebels(fixture, ProvinceId(0), 1000);
    auto simulation = military_sim(fixture);
    ReplayRecorder recorder(7, 666, fixture.world.today(), 1);
    recorded_tick(simulation, recorder);
    const auto* pending = pat::test::army::pending_battle(simulation);
    REQUIRE(pending != nullptr);
    REQUIRE(pending->report != nullptr);
    const auto receipt = *pending->report;
    REQUIRE(simulation.world().army().battle_log.empty());
    continue_and_replay(simulation, fixture, recorder, 2);
    const auto& reports = simulation.world().army().battle_log;
    REQUIRE_FALSE(reports.empty());
    CHECK(std::ranges::count(reports, receipt) == 1);
    CHECK(receipt.sides[0].army == fixture.id);
    CHECK(receipt.sides[1].army == rebel);
}

TEST_CASE("army campaign continuation: production systems advance a saved live siege at its weekly step") {
    auto date = Date::from_ymd(1703, 5, 1);
    while (!is_weekly_slot(1, date + 1))
        date = date + 1;
    SiegeScene fixture(date);
    auto simulation = military_sim(fixture);
    ReplayRecorder recorder(7, 666, fixture.world.today(), 1);
    REQUIRE(simulation.submit(fixture.order()));
    recorded_tick(simulation, recorder);
    REQUIRE(pat::test::army::pending_siege(simulation) != nullptr);
    const auto* before = simulation.world().find_siege_at(pat::test::army::kFort);
    REQUIRE(before != nullptr);
    const auto weekly_date = simulation.world().today();
    const auto progress = before->progress_pm;
    continue_and_replay(simulation, fixture, recorder, 2);
    const auto* after = simulation.world().find_siege_at(pat::test::army::kFort);
    REQUIRE(after != nullptr);
    CHECK(after->last_week == weekly_date);
    CHECK(after->progress_pm > progress);
}

TEST_CASE("army campaign continuation: War front and unpaid payroll resume the same monthly receipts") {
    MovementFixture fixture(Date::from_ymd(1703, 7, 31));
    for (std::uint32_t p = 0; p < fixture.world.provinces().size(); ++p)
        for (std::size_t g = 0; g < economy::kGroupCount; ++g)
            REQUIRE(fixture.world.set_group_size(ProvinceId(p), static_cast<economy::Group>(g), 0) == 0);
    auto unit = *fixture.world.find_army(fixture.id);
    unit.pay_arrears_months = 2;
    unit.morale_x100 = 10000;
    REQUIRE(fixture.world.update_army(unit));
    Front front;
    front.front = kNorthFront;
    front.state = FrontState::War;
    front.state_since = front.call_since = fixture.world.today();
    front.pressure_x100 = 5000;
    front.enemy_x100 = 6000;
    REQUIRE(fixture.world.set_front(front));
    auto simulation = military_sim(fixture);
    ReplayRecorder recorder(7, 666, fixture.world.today(), 1);
    REQUIRE(simulation.submit({DynastyId(0), cmd::AssignToFront{fixture.id, kNorthFront}}));
    recorded_tick(simulation, recorder);
    const auto pending = simulation.pending_internal();
    REQUIRE(std::ranges::any_of(pending, [](const Command& command) {
        const auto* pay = std::get_if<cmd::ApplyArmyAttrition>(&command.payload);
        return pay && pay->reason == cmd::AttritionReason::Pay && !pay->entries.empty() &&
               pay->entries.front().arrears == 3;
    }));
    REQUIRE(std::ranges::any_of(pending, [](const Command& command) {
        const auto* step = std::get_if<cmd::SetFrontState>(&command.payload);
        return step && step->kind == cmd::FrontStep::Monthly;
    }));
    REQUIRE(simulation.world().treasury(economy::AccountRef::of(DynastyId(0))) < 0);
    continue_and_replay(simulation, fixture, recorder, 2);
    const auto* unpaid = simulation.world().find_army(fixture.id);
    REQUIRE(unpaid != nullptr);
    CHECK(unpaid->pay_arrears_months == 3);
    CHECK(bool(unpaid->flags & kArmyUnreliable));
    CHECK(unpaid->pos_kind == PosKind::OnFront);
    REQUIRE(simulation.world().find_front(kNorthFront) != nullptr);
    CHECK(simulation.world().find_front(kNorthFront)->state == FrontState::War);
    CHECK(simulation.world().army().meta.last_front == Date::from_ymd(1703, 8, 1));
    const auto* service = simulation.world().find_front_contribution(kNorthFront, DynastyId(0));
    REQUIRE(service != nullptr);
    CHECK(service->since == Date::from_ymd(1703, 8, 1));
}
