#include "pat/sim/crisis/coup.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <utility>
#include <variant>

#include "../src/sim/permille_bucket.hpp"
#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;

void open_window(World& world) {
    auto realm = world.crisis().realm;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    realm.phase_since = world.today();
    REQUIRE(world.set_crisis_realm(realm));
}

void ready(World& world, PlotId id) {
    const auto* row = world.find_crisis_plot(id);
    REQUIRE(row != nullptr);
    auto finished = *row;
    finished.state = PlotState::Ready;
    finished.readiness_x100 = kMaxPointsX100;
    REQUIRE(world.update_crisis_plot(finished));
}

Simulation with_coup(const Fixture& fixture) {
    auto sim = fixture.simulation();
    sim.add_system(make_coup_system(fixture.rules));
    return sim;
}

}  // namespace

TEST_CASE("crisis coup: ExecuteCoup requires an eligible candidate, organizer, ready plot, and open window") {
    Fixture f;
    const auto plot = f.start();
    const Command order{kOrganizer, cmd::ExecuteCoup{plot}};
    const auto content = f.content();
    open_window(f.world);
    CHECK_FALSE(validate(f.world, order, content).has_value());

    ready(f.world, plot);
    CHECK_FALSE(validate(f.world, {kAlly, cmd::ExecuteCoup{plot}}, content).has_value());
    CHECK(validate(f.world, order, content).has_value());

    auto realm = f.world.crisis().realm;
    realm.phase = kCoupWindowPhase - 1;
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK_FALSE(validate(f.world, order, content).has_value());
    open_window(f.world);
    REQUIRE(f.world.die(f.candidate, CauseOfDeath::Illness));
    CHECK_FALSE(validate(f.world, order, content).has_value());
}

TEST_CASE("crisis coup: an organizer can execute a ready plot with a vacant target") {
    Fixture f;
    open_window(f.world);
    auto realm = f.world.crisis().realm;
    auto order = f.start_order();
    REQUIRE(f.world.die(realm.emperor, CauseOfDeath::Illness));
    realm.emperor = {};
    realm.reign_start = kNoDate;
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + f.rules->balance.emperor_interregnum_days;
    realm.interregnum_reason = InterregnumReason::Contested;
    REQUIRE(f.world.set_crisis_realm(realm));

    CHECK_FALSE(validate(f.world, order, f.content()).has_value());
    std::get<cmd::StartPlot>(order.payload).target = {};
    const auto plot = f.world.crisis().realm.next_plot_id;
    REQUIRE(f.execute({order}).applied == 1);
    ready(f.world, plot);
    CHECK(validate(f.world, {kOrganizer, cmd::ExecuteCoup{plot}}, f.content()).has_value());
}

TEST_CASE("crisis coup: one draw is saved between external execution and internal resolution") {
    Fixture f;
    const auto plot = f.start();
    open_window(f.world);
    ready(f.world, plot);
    auto expected_rng = f.world.rng();
    const auto expected_roll = permille_bucket(expected_rng.stream("crisis.coup", 0).next_u32());

    auto live = with_coup(f);
    const Command order{kOrganizer, cmd::ExecuteCoup{plot}};
    REQUIRE(live.submit(order));
    REQUIRE(live.tick().external_commands.applied == 1);
    const auto* executing = live.world().find_crisis_plot(plot);
    REQUIRE(executing != nullptr);
    CHECK(executing->state == PlotState::Executing);
    CHECK(executing->decision == live.world().today());
    CHECK(live.world().crisis().coup_log.empty());
    CHECK(live.world().rng().save() == expected_rng.save());
    CHECK_FALSE(validate(live.world(), order, f.content()).has_value());

    const auto pending = live.pending_internal();
    const auto is_resolution = [](const Command& candidate) {
        return std::holds_alternative<cmd::ResolveCoup>(candidate.payload);
    };
    const auto result = std::ranges::find_if(pending, is_resolution);
    REQUIRE(result != pending.end());
    CHECK(std::ranges::count_if(pending, is_resolution) == 1);
    const auto resolved = std::get<cmd::ResolveCoup>(result->payload);
    CHECK_FALSE(result->actor.valid());
    CHECK(resolved.plot == plot);
    CHECK(resolved.roll == expected_roll);
    const auto estimate = preview_coup(live.world(), *executing, f.content());
    const auto rolled = roll_coup(estimate, *f.rules, resolved.roll);
    CHECK(resolved.terms == estimate.terms);
    CHECK(resolved.p_success == estimate.p_success);
    CHECK(resolved.p_partial == estimate.p_partial);
    CHECK(resolved.outcome == rolled.outcome);
    CHECK(resolved.severity == rolled.severity);

    // Compare external and internal validation at the same eligible resolution date.
    auto due = live.world();
    due.advance_day();
    REQUIRE(validate(due, *result, f.content(), CommandSource::Internal).has_value());
    CHECK_FALSE(validate(due, *result, f.content(), CommandSource::External).has_value());
    auto altered = *result;
    ++std::get<cmd::ResolveCoup>(altered.payload).p_success;
    CHECK_FALSE(validate(due, altered, f.content(), CommandSource::Internal).has_value());
    altered = *result;
    std::get<cmd::ResolveCoup>(altered.payload).terms.front() = -1;
    CHECK_FALSE(validate(due, altered, f.content(), CommandSource::Internal).has_value());

    auto saved = deserialize_save(serialize_save(live.world(), pending));
    REQUIRE(saved.has_value());
    auto restored = with_coup(f);
    restored.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    CHECK(std::ranges::equal(restored.pending_internal(), pending));
    CHECK(restored.world().compute_hash() == live.world().compute_hash());

    (void)live.tick();
    (void)restored.tick();
    CHECK(live.world().find_crisis_plot(plot) == nullptr);
    CHECK(live.world().crisis_plot_members(plot).empty());
    const auto& log = live.world().crisis().coup_log;
    REQUIRE(log.size() == 1);
    CHECK(log.front().plot == plot);
    CHECK(log.front().date == live.world().today());
    CHECK(log.front().organizer == kOrganizer);
    CHECK(log.front().candidate == f.candidate);
    CHECK(log.front().target == f.head(kCrown));
    CHECK(log.front().outcome == resolved.outcome);
    CHECK(log.front().severity == resolved.severity);
    CHECK(log.front().roll == resolved.roll);
    CHECK(log.front().p_success == resolved.p_success);
    CHECK(log.front().p_partial == resolved.p_partial);
    CHECK(log.front().terms == resolved.terms);
    CHECK(restored.world().crisis().coup_log == log);
    if (resolved.severity == 2 && f.rules->balance.consequences_execution_enabled &&
        f.rules->balance.consequences_hard_execution_pm > 0) {
        (void)expected_rng.stream("crisis.coup", 0).next_u32();
    }
    CHECK(restored.world().compute_hash() == live.world().compute_hash());
    CHECK(live.world().rng().save() == expected_rng.save());

    (void)live.tick();
    (void)restored.tick();
    CHECK(live.world().crisis().coup_log.size() == 1);
    CHECK(live.world().rng().save() == expected_rng.save());
    CHECK(restored.world().compute_hash() == live.world().compute_hash());
    pat::test::require_valid(restored.world());
}

TEST_CASE("crisis coup: the preview explains the recorded odds without consuming a draw") {
    Fixture f;
    const auto id = f.start();
    open_window(f.world);
    ready(f.world, id);
    const auto before = f.world.compute_hash();
    economy::Breakdown difference;
    economy::Breakdown chance;
    const auto* plot = f.world.find_crisis_plot(id);
    REQUIRE(plot != nullptr);
    const auto odds = preview_coup(f.world, *plot, f.content(), &difference, &chance);
    CHECK(difference.root().code == 16400);
    CHECK(difference.root().value == odds.diff_x100);
    CHECK(difference.size() == 1 + kCoupTerms);
    CHECK(difference.is_consistent());
    CHECK(chance.root().code == 16420);
    CHECK(chance.root().value == odds.p_success);
    CHECK(chance.is_consistent());
    CHECK(f.world.compute_hash() == before);
    f.rules->balance.coup_alert_known = 95;
    f.rules->balance.coup_alert_susp = 5;
    CHECK(validate(*f.rules).has_value());
    ++f.rules->balance.coup_alert_susp;
    CHECK_FALSE(validate(*f.rules).has_value());
}

TEST_CASE("crisis coup: weekly AI orders respect the odds, discovery and the player's house") {
    Fixture f;
    bool expect_order = true;
    f.rules->balance.coup_ai_coup_min_pm = 0;
    f.rules->balance.plot_detect_cap = 0;
    SUBCASE("a sufficiently confident organizer acts") {}
    SUBCASE("a player is never volunteered") {
        pat::test::start_game(f.world, kOrganizer);
        expect_order = false;
    }
    SUBCASE("an organizer below its threshold waits") {
        f.rules->balance.coup_ai_coup_min_pm = 1000;
        expect_order = false;
    }
    SUBCASE("discovery preempts the attempt") {
        f.rules->balance.plot_detect_base = 1000;
        f.rules->balance.plot_detect_cap = 1000;
        expect_order = false;
    }
    const auto id = f.start();
    open_window(f.world);
    ready(f.world, id);
    auto live = with_coup(f);
    live.run_days(7);
    (void)live.tick();
    const auto* plot = live.world().find_crisis_plot(id);
    const bool ordered = !live.world().crisis().coup_log.empty()
                             ? live.world().crisis().coup_log.front().outcome != CoupOutcome::PlotExposed
                             : plot && plot->state == PlotState::Executing;
    CHECK(ordered == expect_order);
}

TEST_CASE("crisis coup: an accepted resolution fires once with its original scopes and replays") {
    using namespace pat::sim::events;
    Fixture f;
    const auto id = f.start();
    open_window(f.world);
    ready(f.world, id);
    const auto catalog = Catalog::engine();
    const auto* action_row = catalog.find_on_action_code(action::kCoupResolved);
    REQUIRE(action_row != nullptr);
    CHECK_FALSE(action_row->dormant);
    EventDef event;
    event.id = "test.coup_resolved";
    event.key = event_key(event.id);
    event.scope = ScopeKind::Dynasty;
    event.on = {{action::kCoupResolved, 0}};
    event.saved_names = {"emperor"};
    event.provided_saved = 1;
    auto set = std::make_shared<EventSet>();
    set->events.push_back(event);
    auto live = with_coup(f);
    const auto dispatcher = install_event_systems(live, set, catalog);
    ReplayRecorder recorder(kSeed, 415, kStart, 1);
    REQUIRE(live.submit({kOrganizer, cmd::ExecuteCoup{id}}));
    for (int tick = 0; tick < 2; ++tick) {
        (void)live.tick();
        recorder.after_tick(live);
    }
    REQUIRE(live.world().crisis().coup_log.size() == 1);
    const auto& row = live.world().crisis().coup_log.front();
    REQUIRE(dispatcher->launches().size() == 1);
    const auto& launch = dispatcher->launches().front();
    CHECK(launch.key == event.key);
    CHECK(launch.param == static_cast<std::int32_t>(row.outcome) + 256 * row.severity);
    const Scope organizer{ScopeKind::Dynasty, kOrganizer.value()};
    const Scope emperor{ScopeKind::Character, f.head(kCrown).value()};
    CHECK(launch.scope == organizer);
    CHECK(launch.saved[0] == emperor);
    const auto replay = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    auto copy = with_coup(f);
    const auto again = install_event_systems(copy, set, catalog);
    REQUIRE(play_replay(copy, replay.value()).ok);
    CHECK(again->launches() == dispatcher->launches());
    CHECK(copy.world().compute_hash() == live.world().compute_hash());
    (void)copy.tick();
    CHECK(again->launches().empty());
}
