#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;

constexpr auto reason(PhaseReason value) {
    return static_cast<std::uint16_t>(value);
}

Realm starting(Fixture& f, std::uint8_t phase) {
    auto realm = f.world.crisis().realm;
    realm.phase = realm.max_phase = phase;
    realm.phase_since = kStart - 50;
    return realm;
}
}  // namespace

TEST_CASE("crisis phase: rising thresholds, fractional points and an immediate jump to the highest danger") {
    Fixture f;
    const auto& b = f.rules->balance;
    auto realm = starting(f, 0);
    PhaseSignals signals;
    const auto expect = [&](std::uint8_t target, PhaseReason cause) {
        const auto change = next_phase(realm, signals, b, false);
        REQUIRE(change.has_value());
        CHECK(*change == cmd::SetCrisisPhase{target, realm.phase, reason(cause)});
    };
    realm.stability_x100 = 5500;
    CHECK_FALSE(next_phase(realm, signals, b, true).has_value());
    realm.stability_x100 = 5499;
    expect(1, PhaseReason::Stability);
    realm.stability_x100 = 3500;
    expect(1, PhaseReason::Stability);
    realm.stability_x100 = 3499;
    expect(3, PhaseReason::Stability);
    realm.stability_x100 = 7000;
    signals.opposition_share_pm = 250;
    expect(1, PhaseReason::Stability);
    signals.largest_plot = 1;
    expect(1, PhaseReason::Stability);
    signals.largest_plot = 2;
    expect(2, PhaseReason::Plot);
    signals.largest_plot = 0;
    signals.max_suspicion_x100 = 5999;
    expect(1, PhaseReason::Stability);
    signals.max_suspicion_x100 = 6000;
    expect(2, PhaseReason::Suspicion);
    signals.court_input_x100 = -6999;
    expect(2, PhaseReason::Suspicion);
    signals.court_input_x100 = -7000;
    expect(3, PhaseReason::Stability);
    realm.flags |= kRealmSovereignAway;
    expect(3, PhaseReason::Event);
    realm.illness = Illness::Grave;
    expect(3, PhaseReason::Illness);
    realm.emperor = {};
    realm.stability_x100 = 4500;
    expect(3, PhaseReason::Vacancy);
    realm.phase = 3;
    CHECK_FALSE(next_phase(realm, signals, b, true).has_value());
}

TEST_CASE("crisis phase: no fall while a cause persists and at most one step per monthly review") {
    Fixture f;
    auto realm = starting(f, 3);
    const auto& b = f.rules->balance;
    PhaseSignals signals;
    const auto holds = [&] { CHECK_FALSE(next_phase(realm, signals, b, true).has_value()); };
    const auto falls = [&](std::uint8_t phase) {
        CHECK_FALSE(next_phase(realm, signals, b, false).has_value());
        const auto change = next_phase(realm, signals, b, true);
        REQUIRE(change.has_value());
        CHECK(change->previous == realm.phase);
        CHECK(change->phase == phase);
        set_phase(realm, change->phase, kStart);
        CHECK(realm.max_phase == 3);
    };
    realm.stability_x100 = 4199;
    holds();
    realm.stability_x100 = 4200;
    realm.illness = Illness::Grave;
    holds();
    realm.illness = Illness::Unwell;
    realm.flags |= kRealmSovereignAway;
    holds();
    realm.flags = 0;
    signals.court_input_x100 = -7000;
    holds();
    signals.court_input_x100 = 0;
    falls(2);
    signals.largest_plot = 1;
    holds();
    signals.largest_plot = 0;
    signals.max_suspicion_x100 = 4500;
    holds();
    signals.max_suspicion_x100 = 4499;
    falls(1);
    realm.stability_x100 = 6199;
    holds();
    realm.stability_x100 = 6200;
    signals.opposition_share_pm = 250;
    holds();
    signals.opposition_share_pm = 0;
    falls(0);
    holds();
}

TEST_CASE(
    "crisis phase: typed receipts round trip and stale, external and out-of-range commands cannot notify") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    const Command order{{}, cmd::SetCrisisPhase{2, 0, reason(PhaseReason::Event)}};
    CHECK(static_cast<std::uint16_t>(CommandType::SetCrisisPhase) == 145);
    CHECK_FALSE(validate(f.world, order, f.content(), CommandSource::External));
    const auto apply_one = [&](const Command& action) {
        return process_commands(f.world, {&action, 1}, CommandSource::Internal, f.log, f.content());
    };
    CHECK(apply_one({kPlayer, order.payload}).rejected == 1);
    CHECK(apply_one({{}, cmd::SetCrisisPhase{4, 0, reason(PhaseReason::Event)}}).rejected == 1);
    CHECK(apply_one({{}, cmd::SetCrisisPhase{2, 0, 0}}).rejected == 1);
    CHECK_FALSE(events::autopause_pending(f.world));
    const auto history = f.world.chronicle(kPlayer).size();
    REQUIRE(apply_one(order).applied == 1);
    CHECK(apply_one(order).rejected == 1);
    CHECK(apply_one({{}, cmd::SetCrisisPhase{1, 2, reason(PhaseReason::Stability)}}).rejected == 1);
    const auto& realm = f.world.crisis().realm;
    CHECK(realm.phase == 2);
    CHECK(realm.max_phase == 2);
    CHECK(realm.phase_since == kStart);
    REQUIRE(f.world.chronicle(kPlayer).size() == history + 1);
    CHECK(f.world.chronicle(kPlayer).back().param == kPhaseNoteBase + 2);
    const auto log = CommandLog::deserialize(f.log.serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == f.log);
    const auto messages = events::player_journal(f.world, kPlayer);
    REQUIRE(messages.size() == 1);
    CHECK(messages[0].key == events::event_key(phase_text_key(2)));
    CHECK(events::autopause_pending(f.world));
    const auto saved = deserialize_save(serialize_save(f.world, {}));
    REQUIRE(saved.has_value());
    CHECK(saved.value().world.compute_hash() == f.world.compute_hash());
    CHECK(events::autopause_pending(saved.value().world));
    CHECK(f.execute({{kPlayer, cmd::AcknowledgeJournal{messages[0].seq}}}).applied == 1);
    CHECK_FALSE(events::autopause_pending(f.world));
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis phase: accepted suspicion opens phase two once and carries the old phase to E11") {
    Fixture f;
    REQUIRE(f.world.set_crisis_realm(starting(f, 1)));
    const std::array commands{
        change_suspicion(kOrganizer, 5999, SuspicionReason::Event),
        change_suspicion(kOrganizer, 1, SuspicionReason::Event),
        change_suspicion(kAlly, 7500, SuspicionReason::Event),
    };
    events::Dispatcher dispatcher(std::make_shared<events::EventSet>(), events::Catalog::engine());
    dispatcher.rebaseline(f.world);
    const auto receipt = process_commands(f.world, commands, CommandSource::Internal, f.log, f.content());
    CHECK(receipt.rejected == 0);
    REQUIRE(receipt.applied == 4);
    const auto entries = f.log.entries();
    REQUIRE(entries.size() == 4);
    const auto* change = std::get_if<cmd::SetCrisisPhase>(&entries[2].command.payload);
    REQUIRE(change != nullptr);
    CHECK(*change == cmd::SetCrisisPhase{2, 1, reason(PhaseReason::Suspicion)});
    dispatcher.run(f.world, entries);
    const auto rows = dispatcher.occurrences();
    REQUIRE(std::ranges::count(rows, events::action::kCrisisPhaseChanged, &events::Occurrence::action) == 1);
    const auto row =
        std::ranges::find(rows, events::action::kCrisisPhaseChanged, &events::Occurrence::action);
    CHECK(row->param == 258);
    CHECK_FALSE(events::autopause_pending(f.world));
}

TEST_CASE("crisis phase: the departure order and its generated warning reproduce after a replay") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    auto live = f.simulation();
    const Command away{{}, cmd::SetRealmInput{5, 1, kRealmSovereignAway}};
    live.restore_state(f.world, {away});
    ReplayRecorder recorder(kSeed, 407, kStart, 1);
    const auto& tick = live.tick();
    REQUIRE(tick.internal_commands.rejected == 0);
    CHECK(live.world().crisis().realm.phase == kCoupWindowPhase);
    CHECK(events::autopause_pending(live.world()));
    recorder.after_tick(live);
    const auto copy = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(copy.has_value());
    auto replay = f.simulation();
    replay.restore_state(f.world, {away});
    REQUIRE(play_replay(replay, copy.value()).ok);
    CHECK(replay.command_log() == live.command_log());
    CHECK(replay.world().compute_hash() == live.world().compute_hash());
}
