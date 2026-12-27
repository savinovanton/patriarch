#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/visibility.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "../src/sim/permille_bucket.hpp"
#include "crisis_plot_fixture.hpp"

namespace {
using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;
using namespace pat::sim::events;
using Verdict = cmd::ResolveDenunciation;

// Freeze weekly plot progress so the report is the only consumer of crisis.plot.
Simulation cases(const Fixture& f) {
    Simulation live(f.world);
    live.set_crisis_content(f.rules);
    live.set_court_content(f.court_rules);
    return live;
}

const Occurrence& only(const Dispatcher& dispatcher, std::uint16_t action_code) {
    const auto& events = dispatcher.occurrences();
    REQUIRE(std::ranges::count(events, action_code, &Occurrence::action) == 1);
    return *std::ranges::find(events, action_code, &Occurrence::action);
}

const Verdict& verdict(const Simulation& live) {
    const auto entries = live.command_log().entries();
    const auto is_verdict = [](const LoggedCommand& entry) {
        return entry.accepted() && std::holds_alternative<Verdict>(entry.command.payload);
    };
    REQUIRE(std::ranges::count_if(entries, is_verdict) == 1);
    const auto found = std::ranges::find_if(entries, is_verdict);
    CHECK(found->source == CommandSource::Internal);
    return std::get<Verdict>(found->command.payload);
}

void advance_to(World& world, Date day) {
    while (world.today() < day)
        (void)world.advance_day();
}

}  // namespace

TEST_CASE("crisis reports: only eligible targets and visible plots, no bypass by guessing an ID") {
    Fixture f;
    const auto plot = f.start();
    const auto content = f.content();
    const auto denied = [&](cmd::Denounce order, std::uint16_t code) {
        const auto result = validate(f.world, {kPlayer, order}, content);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == code);
    };
    denied({0, kPlayer}, 23);
    denied({0, kCrown}, 26);
    denied({0, DynastyId{}}, 26);
    denied({plot, kOrganizer}, 2);
    denied({plot + 1, kOrganizer}, 2);
    CHECK_FALSE(validate(f.world, {{}, cmd::Denounce{0, kOrganizer}}, content).has_value());
    CHECK(validate(f.world, {kPlayer, cmd::Denounce{0, kOrganizer}}, content).has_value());
    auto visible = *f.world.find_crisis_plot(plot);
    visible.exposure_x100 = 3000;
    REQUIRE(f.world.update_crisis_plot(visible));
    CHECK(validate(f.world, {kPlayer, cmd::Denounce{plot, kOrganizer}}, content).has_value());
    const auto adjust = change_suspicion(kOrganizer, 100, SuspicionReason::Event);
    CHECK_FALSE(validate(f.world, adjust, content, CommandSource::External).has_value());
    CHECK(validate(f.world, adjust, content, CommandSource::Internal).has_value());
    REQUIRE(f.execute({{kPlayer, cmd::Denounce{plot, kOrganizer}}}).applied == 1);
    denied({0, kOrganizer}, 24);
    denied({0, kAlly}, 25);
    const auto& row = f.world.crisis().denunciations.front();
    CHECK(row.filed == kStart);
    CHECK(row.resolve_on == kStart + 30);
    const Command order{{}, resolve_report(f.world, row, content, 0)};
    CHECK_FALSE(validate(f.world, order, content, CommandSource::Internal).has_value());
    advance_to(f.world, kStart + 30);
    CHECK_FALSE(validate(f.world, order, content, CommandSource::External).has_value());
    CHECK(validate(f.world, order, content, CommandSource::Internal).has_value());
    auto tampered = order;
    ++std::get<Verdict>(tampered.payload).p_confirm;
    CHECK_FALSE(validate(f.world, tampered, content, CommandSource::Internal).has_value());
    tampered = order;
    std::get<Verdict>(tampered.payload).roll = 1000;
    CHECK_FALSE(validate(f.world, tampered, content, CommandSource::Internal).has_value());
}

TEST_CASE("crisis reports THR-A2: false report, exact day, saved deadline, order preview and replay") {
    Fixture f;
    auto& b = f.rules->balance;
    b.suspicion_false_expose_min = b.suspicion_false_expose_max = 1000;
    const auto catalog = Catalog::engine();
    auto set = std::make_shared<const EventSet>();
    auto live = cases(f);
    const auto dispatch = install_event_systems(live, set, catalog);
    const auto report = Command{kPlayer, cmd::Denounce{0, kOrganizer}};
    const auto before_honor = f.world.dynasties().honor[kPlayer.index()];
    const auto from = f.head(kOrganizer);
    const auto to = f.head(kPlayer);
    const auto before_opinion = f.world.get_opinion(from, to);
    ReplayRecorder recorder(kSeed, 411, kStart, 1);
    REQUIRE(live.submit(report));
    for (int day = 1; day <= 30; ++day) {
        (void)live.tick();
        recorder.after_tick(live);
        REQUIRE(live.world().crisis().denunciations.size() == 1);
    }
    const auto before_rng = live.world().rng().save();
    auto expected = live.world().rng();
    const auto roll = permille_bucket(expected.stream("crisis.plot", 0).next_u32());
    const auto projected = live.order_snapshot();
    CHECK(projected->crisis().denunciations.empty());
    CHECK(projected->crisis_suspicion_x100(kPlayer) == 2000);
    CHECK(live.world().rng().save() == before_rng);
    const auto& tick = live.tick();
    recorder.after_tick(live);
    CHECK(tick.internal_commands.rejected == 0);
    CHECK(live.world().crisis().denunciations.empty());
    CHECK(live.world().today() == kStart + 31);
    CHECK(verdict(live).roll == roll);
    CHECK(verdict(live).verdict == Verdict::kFalse);
    CHECK(live.world().rng().save() == expected.save());
    CHECK(live.world().dynasties().honor[kPlayer.index()] == before_honor - 20);
    CHECK(live.world().crisis_suspicion_x100(kPlayer) == 2000);
    CHECK(live.world().crisis_suspicion_x100(kOrganizer) == 0);
    CHECK(live.world().get_opinion(from, to) == before_opinion - pat::core::Fixed32::from_int(20));
    const auto& resolved = only(*dispatch, action::kDenunciationResolved);
    CHECK(resolved.param == Verdict::kFalse);
    CHECK(resolved.roots[0] == Scope::make(ScopeKind::Dynasty, kPlayer.value()));
    CHECK(resolved.roots[1] == Scope::make(ScopeKind::Dynasty, kOrganizer.value()));

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(live)));
    REQUIRE(replay.has_value());
    auto copy = cases(f);
    const auto again = install_event_systems(copy, set, catalog);
    REQUIRE(play_replay(copy, replay.value()).ok);
    CHECK(copy.world().compute_hash() == live.world().compute_hash());
    CHECK(only(*again, action::kDenunciationResolved) == resolved);

    auto saved = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(saved.has_value());
    auto& world = saved.value().world;
    advance_to(world, kStart + 90);
    const auto too_soon = validate(world, report, f.content());
    REQUIRE_FALSE(too_soon.has_value());
    CHECK(too_soon.error().code == 25);
    CHECK(too_soon.error().retry_on == kStart + 91);
    (void)world.advance_day();
    CHECK(validate(world, report, f.content()).has_value());
}

TEST_CASE("crisis reports THR-A2: the informer and accused receive one adjustment each, with live scopes") {
    Fixture f;
    auto& b = f.rules->balance;
    b.suspicion_confirm_min = b.suspicion_confirm_max = 1000;
    b.suspicion_investigation_days = 1;
    const auto id = f.start();
    bool involved = false;
    SUBCASE("outsider with a public lead") {
        auto plot = *f.world.find_crisis_plot(id);
        plot.exposure_x100 = kRumourVisibleX100;
        REQUIRE(f.world.update_crisis_plot(plot));
    }
    SUBCASE("insider receives reduced sanctions as well as a reward") {
        involved = true;
        REQUIRE(f.world.add_crisis_plot_member({id, f.head(kPlayer), kPlayer, PlotRole::Member, kStart, {}}));
    }
    for (auto person : {f.head(kAlly), f.person(kAlly)}) {
        const auto house = f.world.characters().dynasty[person.index()];
        REQUIRE(f.world.add_crisis_plot_member({id, person, house, PlotRole::Member, kStart, {}}));
    }
    REQUIRE(f.world.set_crisis_suspicion({kPlayer, 2000, 0, kStart}));
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 4000, 1, kStart}));
    const auto before_honor = f.world.dynasties().honor[kPlayer.index()];
    const auto before_favor = f.world.court_favor_x100(kPlayer);
    auto live = cases(f);
    const auto catalog = Catalog::engine();
    for (const auto code : {action::kDenunciationResolved, action::kSuspicionThreshold}) {
        const auto* hook = catalog.find_on_action_code(code);
        REQUIRE(hook != nullptr);
        CHECK_FALSE(hook->dormant);
    }
    const auto dispatcher = install_event_systems(live, std::make_shared<const EventSet>(), catalog);
    REQUIRE(live.submit({kPlayer, cmd::Denounce{id, kOrganizer}}));
    REQUIRE(live.tick().external_commands.applied == 1);
    auto saved = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(saved.has_value());
    auto restored = cases(f);
    const auto again = install_event_systems(restored, std::make_shared<const EventSet>(), catalog);
    restored.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    CHECK(live.tick().internal_commands.rejected == 0);
    CHECK(restored.tick().internal_commands.rejected == 0);
    const auto& world = live.world();
    CHECK(world.compute_hash() == restored.world().compute_hash());
    CHECK(verdict(live).verdict == Verdict::kConfirmed);
    CHECK(world.crisis().denunciations.empty());
    CHECK(world.find_crisis_plot(id) == nullptr);
    CHECK(world.crisis_suspicion_x100(kPlayer) == 500);
    CHECK(world.crisis_suspicion_x100(kOrganizer) == 9000);
    CHECK(world.crisis_suspicion_x100(kAlly) == 2500);
    // An insider loses 30 * 1/2 for early discovery * 1/2 for reporting, rounded toward zero.
    CHECK(world.dynasties().honor[kPlayer.index()] == before_honor + 10 - (involved ? 7 : 0));
    CHECK(world.court_favor_x100(kPlayer) == before_favor + 500);
    CHECK(only(*dispatcher, action::kDenunciationResolved).param == Verdict::kConfirmed);
    const auto& threshold = only(*dispatcher, action::kSuspicionThreshold);
    CHECK(threshold.param == 3);
    CHECK(threshold.roots[0] == Scope::make(ScopeKind::Dynasty, kOrganizer.value()));
    CHECK(only(*again, action::kSuspicionThreshold) == threshold);
    CHECK(only(*dispatcher, action::kPlotDiscovered).provided[2] ==
          Scope::make(ScopeKind::Character, f.head(kPlayer).value()));
    const auto entries = live.command_log().entries();
    CHECK(std::ranges::count_if(entries, [](const LoggedCommand& entry) {
              const auto* adjust = std::get_if<cmd::AdjustSuspicion>(&entry.command.payload);
              return adjust && adjust->crossed == 1;
          }) == 1);
}

TEST_CASE("crisis reports: an inconclusive case leaves its parties and plot alone") {
    Fixture f;
    f.rules->balance.suspicion_confirm_min = f.rules->balance.suspicion_confirm_max = 0;
    f.rules->balance.suspicion_investigation_days = 1;
    const auto id = f.start();
    auto live = cases(f);
    REQUIRE(live.submit({kPlayer, cmd::Denounce{0, kOrganizer}}));
    REQUIRE(live.tick().external_commands.applied == 1);
    REQUIRE(live.tick().internal_commands.rejected == 0);
    CHECK(verdict(live).verdict == Verdict::kInconclusive);
    CHECK(live.world().find_crisis_plot(id) != nullptr);
    CHECK(live.world().crisis().denunciations.empty());
    CHECK(live.world().crisis().suspicion.empty());
    CHECK(live.world().dynasties().honor == f.world.dynasties().honor);
}

TEST_CASE("crisis reports: ordinary discovery charges each house just once") {
    Fixture f;
    const auto id = f.start();
    for (auto person : {f.head(kAlly), f.person(kAlly)})
        REQUIRE(f.world.add_crisis_plot_member({id, person, kAlly, PlotRole::Member, kStart, {}}));
    const Command exposed{{}, cmd::AdvancePlot{id, cmd::AdvancePlot::kDiscovered, 0, 0, 0, kPlotKnown}};
    const auto result = process_commands(f.world, {&exposed, 1}, CommandSource::Internal, f.log, f.content());
    CHECK(result.rejected == 0);
    CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 4000);
    CHECK(f.world.crisis_suspicion_x100(kAlly) == 2500);
}
