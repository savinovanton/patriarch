#include "pat/data/content_source.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/events/crisis.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/world_host.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "court_fixture.hpp"
#include "crisis_plot_fixture.hpp"
#include "event_compile_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::events;
using namespace pat::sim::crisis;

Scope house(DynastyId id) {
    return Scope::make(ScopeKind::Dynasty, id.value());
}
Scope who(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}
Scope empire() {
    return Scope::make(ScopeKind::Realm, 0);
}
TriggerEnv environment(const Fixture& f) {
    TriggerEnv env;
    env.world = &f.world;
    env.crisis = f.rules.get();
    env.court = f.court_rules.get();
    return env;
}
Word points(std::int32_t n) {
    return word_from_fixed(pat::core::Fixed64::from_ratio(n, 100));
}
}  // namespace

TEST_CASE("event crisis: reserved numbers all have live entries, localized tooltips and dispatchers") {
    const auto catalog = Catalog::standard();
    std::array<bool, 17> reads{};
    std::array<bool, 9> writes{};
    pat::data::MemorySource source("event crisis");
    const char* file = "loc/ru/events/tooltip_crisis.pd";
    source.add(file, pat::court_fixture::shipped_text(file));
    const auto loaded = pat::loc::load_localization(source);
    REQUIRE(loaded.ok());
    for (const auto& entry : catalog.entries()) {
        if (entry.code >= 1270 && entry.code <= 1286) {
            REQUIRE((entry.space == NameSpace::Value || entry.space == NameSpace::Predicate));
            CHECK_FALSE(reads[entry.code - 1270]);
            reads[entry.code - 1270] = true;
        } else if (entry.code >= 2360 && entry.code <= 2368) {
            REQUIRE(entry.space == NameSpace::Effect);
            CHECK_FALSE(writes[entry.code - 2360]);
            writes[entry.code - 2360] = true;
        } else
            continue;
        CAPTURE(entry.name);
        CHECK(entry.stub.empty());
        CHECK_FALSE(entry.example.empty());
        const auto key = tooltip_key(entry);
        REQUIRE(loaded.localizer.contains("ru", key));
        if (entry.space == NameSpace::Effect) {
            for (const auto& param : loaded.localizer.parameters("ru", key))
                CHECK(std::ranges::any_of(entry.args, [&](const auto& a) { return a.name == param; }));
        }
    }
    CHECK(std::ranges::count(reads, true) == 17);
    CHECK(std::ranges::count(writes, true) == 9);
    for (std::uint16_t code = 110; code <= 119; ++code) {
        const auto* hook = catalog.find_on_action_code(code);
        REQUIRE(hook != nullptr);
        CHECK_FALSE(hook->reserved);
    }
}

TEST_CASE("event crisis: unrounded realm readings, scopes and empty interregnum transitions") {
    Fixture f;
    const auto catalog = Catalog::standard();
    WorldVmHost host(f.world, catalog, environment(f));
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5499;
    realm.phase = realm.max_phase = 1;
    realm.illness = Illness::Unwell;
    realm.illness_since = kStart;
    realm.guard_control_x100 = 9999;
    realm.authority_x100 = 1;
    for (std::size_t i = 0; i < kComponentCount; ++i)
        realm.contrib_x100[i] = -100 - static_cast<std::int32_t>(i);
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(host.load(empire(), kValStability, {}) == points(5499));
    CHECK(host.load(empire(), kValCrisisPhase, {}) == word_from_int(1));
    CHECK(host.load(empire(), kValEmperorHealthStage, {}) == word_from_int(1));
    CHECK(host.load(empire(), kValGuardControl, {}) == points(9999));
    CHECK(host.load(empire(), kValEmperorAuthority, {}) == points(1));
    for (std::int32_t i = 0; i < static_cast<std::int32_t>(kComponentCount); ++i) {
        CHECK(host.load(empire(), kValStabilityComponent, std::array{word_from_int(i)}) == points(-100 - i));
    }
    CHECK(host.load(empire(), kValStabilityComponent, std::array{word_from_int(8)}) == 0);
    CHECK(host.load(empire(), kValStabilityComponent, {}) == 0);
    CHECK_FALSE(host.predicate(empire(), kTrigThroneVacant, {}));
    CHECK(host.transition(empire(), 11) == who(f.head(kCrown)));
    CHECK(host.transition(empire(), 12) == house(kCrown));
    CHECK(host.predicate(who(f.head(kCrown)), kTrigIsEmperor, {}));
    CHECK_FALSE(host.predicate(who(f.candidate), kTrigIsEmperor, {}));
    CHECK(host.predicate(house(kCrown), kTrigHoldsThrone, {}));
    CHECK(host.load(empire(), kValInterregnumDaysLeft, {}) == 0);
    CHECK(host.predicate(who(f.candidate), kTrigHasClaim, {}));
    CHECK_FALSE(host.predicate(who(f.head(kAlly)), kTrigHasClaim, {}));
    CHECK(host.load(who(f.head(kAlly)), kValClaimStrength, {}) == 0);
    const auto expected = claim_strength(f.world, f.candidate, realm.emperor, f.content());
    CHECK(host.load(who(f.candidate), kValClaimStrength, {}) == points(expected.strength_x100));
    std::vector<Scope> rows;
    CHECK(host.list(house(kCrown), 6, 0, rows));
    CHECK(rows.empty());
    CHECK_FALSE(host.list(house(kCrown), 6, 1, rows));
    REQUIRE(rows.size() == 1);
    CHECK(rows.front() == who(f.candidate));

    realm.emperor = {};
    realm.phase = realm.max_phase = 3;
    realm.interregnum_since = kStart;
    realm.interregnum_until = kStart + 90;
    realm.interregnum_reason = InterregnumReason::NoHeir;
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(host.predicate(empire(), kTrigThroneVacant, {}));
    CHECK_FALSE(host.predicate(house(kCrown), kTrigHoldsThrone, {}));
    CHECK(host.transition(empire(), 11).empty());
    CHECK(host.transition(empire(), 12).empty());
    CHECK(host.load(empire(), kValInterregnumDaysLeft, {}) == word_from_int(90));
    realm.interregnum_until = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(host.load(empire(), kValInterregnumDaysLeft, {}) == 0);
}

TEST_CASE("event crisis: a rumor is not a known plot, membership works on both scopes") {
    Fixture f;
    const auto catalog = Catalog::standard();
    WorldVmHost host(f.world, catalog, environment(f));
    CHECK_FALSE(host.predicate(house(kOrganizer), kTrigInPlot, {}));
    CHECK(host.load(house(kOrganizer), kValPlotStrength, {}) == 0);
    CHECK(host.load(house(kOrganizer), kValStance, {}) == 0);
    REQUIRE(f.world.set_crisis_stance({kOrganizer, Stance::Plotter, -4000, kStart, kNoDate}));
    CHECK(host.load(house(kOrganizer), kValStance, {}) == word_from_int(3));
    REQUIRE(f.world.set_crisis_suspicion({kAlly, 5999, 1, kStart}));
    CHECK(host.load(house(kAlly), kValSuspicion, {}) == points(5999));
    CHECK(host.load(house(kOrganizer), kValSuspicion, {}) == 0);
    const auto id = f.start();
    CHECK(host.predicate(house(kOrganizer), kTrigInPlot, {}));
    CHECK(host.predicate(who(f.head(kOrganizer)), kTrigInPlot, {}));
    CHECK_FALSE(host.predicate(house(kAlly), kTrigInPlot, {}));
    auto plot = *f.world.find_crisis_plot(id);
    plot.exposure_x100 = 3000;
    REQUIRE(f.world.update_crisis_plot(plot));
    CHECK_FALSE(host.predicate(house(kOrganizer), kTrigPlotKnown, {}));
    plot.known = 1;
    REQUIRE(f.world.update_crisis_plot(plot));
    CHECK(host.predicate(house(kOrganizer), kTrigPlotKnown, {}));
    auto member = f.world.crisis_plot_members(id).front();
    member.contrib[0] = 42;
    REQUIRE(f.world.update_crisis_plot_member(member));
    CHECK(host.load(house(kOrganizer), kValPlotStrength, {}) == word_from_int(42));
}

TEST_CASE("event crisis: a compiled realm event reads components and commits consecutive guard shifts") {
    const auto catalog = Catalog::standard();
    const auto compiled = pat::event_fixture::compile_event_files({{"events/danger.pd", R"(
event "t.crisis" {
    scope = realm type = hidden category = general on = on_game_start
    trigger {
        stability >= 75 stability_component.court = 0 crisis_phase = 0
        throne_vacant = no emperor_health_stage = 0 guard_control < 1
        emperor = { is_emperor = yes }
        emperor_dynasty = { holds_throne = yes any_claimant = { has_claim = yes } }
    }
    immediate {
        adjust_realm = { input = war_fatigue delta = 2.5 }
        set_realm_flag = { flag = war_active value = yes }
        adjust_guard_control = 4
        adjust_guard_control = -1
        emperor_dynasty = { adjust_suspicion = { delta = 1.5 } }
    }
}
)"}},
                                                                  {},
                                                                  catalog);
    INFO(compiled.all_errors());
    REQUIRE(compiled.ok());
    const auto* event = compiled.set->find("t.crisis");
    REQUIRE(event != nullptr);
    REQUIRE(event->trigger.has_value());
    REQUIRE(event->immediate.has_value());
    Fixture f;
    EffectEnv env;
    env.triggers = environment(f);
    WorldVmHost host(f.world, catalog, env.triggers);
    Vm vm;
    RunOptions options;
    options.kind = Kind::Trigger;
    options.root = empire();
    REQUIRE(vm.run(*event->trigger, host, options).truthy());
    options.kind = Kind::Effect;
    const auto emitted = vm.run(*event->immediate, host, options);
    REQUIRE(emitted.ok);
    std::vector<Command> orders;
    std::vector<EffectIssue> issues;
    CHECK(effects_to_commands(env, emitted.commands, orders, &issues) == 5);
    REQUIRE(issues.empty());
    CHECK(f.world.crisis().realm.guard_shift_x100 == 0);
    const auto stats = process_commands(f.world, orders, CommandSource::Internal, f.log, f.content());
    REQUIRE(stats.rejected == 0);
    const auto& realm = f.world.crisis().realm;
    CHECK(realm.war_fatigue_x100 == 250);
    CHECK((realm.flags & kRealmAtWar) != 0);
    CHECK(realm.guard_shift_x100 == 300);
    CHECK(f.world.crisis_suspicion_x100(kCrown) == 150);
}

TEST_CASE("event crisis: only a player's chosen option can join a hidden plot on their behalf") {
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    EffectEnv env;
    env.triggers = environment(f);
    std::vector<Command> orders;
    const auto id = f.world.crisis().realm.next_plot_id;
    REQUIRE(
        effect_commands(env, kEffStartPlot, house(kOrganizer), std::array{who(f.candidate).word()}, orders) ==
        EffectStatus::Issued);
    REQUIRE(orders.size() == 1);
    CHECK(orders.front() == f.start_order());
    REQUIRE(process_commands(f.world, orders, CommandSource::Internal, f.log, f.content()).rejected == 0);
    orders.clear();
    const std::array args{word_from_int(static_cast<std::int32_t>(id)), who(f.head(kPlayer)).word()};
    CHECK(effect_commands(env, kEffJoinPlot, house(kPlayer), args, orders) == EffectStatus::BadArgument);
    CHECK(orders.empty());
    env.player_choice = true;
    REQUIRE(effect_commands(env, kEffJoinPlot, house(kPlayer), args, orders) == EffectStatus::Issued);
    REQUIRE(process_commands(f.world, orders, CommandSource::Internal, f.log, f.content()).rejected == 0);
    CHECK(f.world.crisis_plot_of(f.head(kPlayer)) == id);
}

TEST_CASE("event crisis: throne effects enforce scope, historical anchors and normal command validation") {
    Fixture f;
    EffectEnv env;
    env.triggers = environment(f);
    std::vector<Command> orders;
    const auto candidate = std::array{who(f.candidate).word()};
    CHECK(effect_commands(env, kEffDesignateHeir, house(kAlly), candidate, orders) == EffectStatus::BadScope);
    REQUIRE(effect_commands(env, kEffDesignateHeir, house(kCrown), candidate, orders) ==
            EffectStatus::Issued);
    CHECK(orders.back().actor == kCrown);
    CHECK(std::get<cmd::SetHeir>(orders.back().payload).heir == f.candidate);
    REQUIRE(effect_commands(env, kEffPressClaim, who(f.candidate), std::array{word_from_int(3)}, orders) ==
            EffectStatus::Issued);
    CHECK(std::get<cmd::PressClaim>(orders.back().payload).basis == ClaimBasis::Force);
    CHECK(orders.back().actor == kCrown);
    orders.clear();
    const auto root = who(f.head(kCrown));
    CHECK(effect_commands(env, kEffTransferThrone, root, candidate, orders) == EffectStatus::BadArgument);
    env.historical_anchor = true;
    auto meta = f.world.event_state().meta;
    meta.anchors_enabled = 0;
    REQUIRE(f.world.set_event_meta(meta));
    CHECK(effect_commands(env, kEffTransferThrone, root, candidate, orders) == EffectStatus::BadArgument);
    meta.anchors_enabled = 1;
    REQUIRE(f.world.set_event_meta(meta));
    REQUIRE(effect_commands(env, kEffTransferThrone, root, candidate, orders) == EffectStatus::Issued);
    REQUIRE(orders.size() == 1);
    const auto external = validate(f.world, orders.front(), f.content(), CommandSource::External);
    REQUIRE_FALSE(external.has_value());
    CHECK(external.error().reason == Rejection::NotAuthorized);
    REQUIRE(process_commands(f.world, orders, CommandSource::External, f.log, f.content()).rejected == 1);
    CHECK(f.log.entries().back().outcome == external.error().reason);
    REQUIRE(validate(f.world, orders.front(), f.content(), CommandSource::Internal).has_value());
    REQUIRE(process_commands(f.world, orders, CommandSource::Internal, f.log, f.content()).rejected == 0);
    CHECK(f.world.crisis().realm.emperor == f.candidate);
    CHECK(process_commands(f.world, orders, CommandSource::Internal, f.log, f.content()).rejected == 1);
}

TEST_CASE("event crisis: malformed arguments do not issue commands") {
    Fixture f;
    EffectEnv env;
    env.triggers = environment(f);
    std::vector<Command> orders;
    for (const auto n : {-101, 101}) {
        const auto amount = word_from_int(n);
        CHECK(effect_commands(env, kEffAdjustSuspicion, house(kAlly), std::array{amount}, orders) ==
              EffectStatus::BadArgument);
        CHECK(effect_commands(env, kEffAdjustGuardControl, empire(), std::array{amount}, orders) ==
              EffectStatus::BadArgument);
        CHECK(effect_commands(env, kEffAdjustRealm, empire(), std::array{Word{0}, amount}, orders) ==
              EffectStatus::BadArgument);
    }
    CHECK(effect_commands(
              env, kEffAdjustSuspicion, house(kAlly), std::array{Word{0}, word_from_int(12)}, orders) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffSetRealmFlag, empire(), std::array{word_from_int(2), Word{1}}, orders) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(
              env, kEffJoinPlot, house(kAlly), std::array{points(50), who(f.head(kAlly)).word()}, orders) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffStartPlot, house(kAlly), std::array{house(kAlly).word()}, orders) ==
          EffectStatus::BadArgument);
    CHECK(effect_commands(env, kEffPressClaim, who(f.candidate), std::array{word_from_int(4)}, orders) ==
          EffectStatus::BadArgument);
    CHECK(orders.empty());
}
