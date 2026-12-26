#include "pat/core/fixed.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "marriage_test_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::events;
using pat::core::Fixed32;

static_assert(action::kFeudLevelChanged == 26);
static_assert(action::kReconciled == 27);
static_assert(action::kHouseConflictThreshold == 28);

constexpr std::string_view kLevelEvent = "test.feud_level";
constexpr std::string_view kMediationEvent = "test.feud_mediation";
constexpr std::string_view kPeaceEvent = "test.feud_peace";
constexpr std::string_view kThresholdEvent = "test.feud_threshold";

Scope character(CharacterId id) {
    return Scope::make(ScopeKind::Character, id.value());
}

Scope dynasty(DynastyId id) {
    return Scope::make(ScopeKind::Dynasty, id.value());
}

struct House : pat::test::marriage::Scene {
    CharacterId a = person(groom_house, Sex::Male);
    CharacterId b = person(groom_house, Sex::Male);
    CharacterId c = person(groom_house, Sex::Female);

    House() { REQUIRE(world.set_dynasty_head(groom_house, groom)); }
};

EventDef subscriber(std::string_view name,
                    ScopeKind scope,
                    std::uint16_t action_code,
                    std::uint8_t role,
                    std::vector<std::string> provided = {}) {
    EventDef def;
    def.id = name;
    def.key = event_key(name);
    def.scope = scope;
    def.on = {{action_code, role}};
    def.provided_saved = static_cast<std::uint8_t>(provided.size());
    def.saved_names = std::move(provided);
    return def;
}

std::shared_ptr<const EventSet> observers() {
    auto set = std::make_shared<EventSet>();
    set->events = {
        subscriber(kLevelEvent, ScopeKind::Character, action::kFeudLevelChanged, 0, {"holder", "target"}),
        subscriber(kMediationEvent, ScopeKind::Character, action::kReconciled, 1, {"mediator"}),
        subscriber(kPeaceEvent, ScopeKind::Dynasty, action::kReconciled, 2, {"b", "mediator", "a"}),
        subscriber(kThresholdEvent, ScopeKind::Dynasty, action::kHouseConflictThreshold, 0),
    };
    std::ranges::sort(set->events, {}, &EventDef::key);
    return set;
}

struct Dispatch {
    Simulation sim;
    std::shared_ptr<Dispatcher> dispatcher;

    explicit Dispatch(World world)
        : sim(std::move(world)), dispatcher(install_event_systems(sim, observers(), Catalog::standard())) {}

    void queue(std::vector<Command> commands) { sim.restore_state(sim.world(), std::move(commands)); }

    std::vector<Occurrence> occurrences(std::uint16_t action_code) const {
        std::vector<Occurrence> result;
        std::ranges::copy_if(dispatcher->occurrences(),
                             std::back_inserter(result),
                             [&](const Occurrence& entry) { return entry.action == action_code; });
        return result;
    }

    bool launched(std::string_view event,
                  Scope root,
                  std::int32_t param,
                  std::initializer_list<Scope> saved = {}) const {
        return std::ranges::any_of(dispatcher->launches(), [&](const Launch& launch) {
            return launch.key == event_key(event) && launch.scope == root && launch.param == param &&
                   std::ranges::equal(saved, std::span(launch.saved).first(saved.size()));
        });
    }
};

Command level(CharacterId from, CharacterId to, FeudLevel after, FeudChange reason = FeudChange::Escalated) {
    return {{}, cmd::SetFeudLevel{from, to, after, reason}};
}

Occurrence directed_change(CharacterId from, CharacterId to, DynastyId house, std::int32_t param) {
    return {.action = action::kFeudLevelChanged,
            .root_count = 3,
            .roots = {character(from), character(to), dynasty(house)},
            .provided = {character(from), character(to)},
            .param = param};
}

}  // namespace

TEST_CASE("feud dispatch: accepted commands keep each real directional change and its previous level") {
    House house;
    REQUIRE(house.world.set_feud_level(house.a, house.b, FeudLevel::Cooling, house.world.today()));
    REQUIRE(house.world.set_feud_level(house.b, house.a, FeudLevel::Feud, house.world.today()));
    Dispatch run(house.world);
    run.queue({level(house.a, house.b, FeudLevel::Rivalry),
               level(house.a, house.b, FeudLevel::Cooling, FeudChange::Cooled),
               level(house.a, house.b, FeudLevel::Rivalry),
               level(house.a, house.b, FeudLevel::Rivalry),
               level(house.a, house.c, FeudLevel::None, FeudChange::Cooled),
               level(house.b, house.a, FeudLevel::Rivalry, FeudChange::Cooled),
               level(house.a, house.bride, FeudLevel::Feud)});
    const auto& tick = run.sim.tick();
    CHECK(tick.internal_commands.applied == 6);
    CHECK(tick.internal_commands.rejected == 1);

    const auto changes = run.occurrences(action::kFeudLevelChanged);
    REQUIRE(changes.size() == 4);
    CHECK(std::ranges::count(changes, directed_change(house.a, house.b, house.groom_house, 2 + 256 * 1)) ==
          2);
    CHECK(std::ranges::count(changes, directed_change(house.a, house.b, house.groom_house, 1 + 256 * 2)) ==
          1);
    CHECK(std::ranges::count(changes, directed_change(house.b, house.a, house.groom_house, 2 + 256 * 3)) ==
          1);
    CHECK(
        run.launched(kLevelEvent, character(house.a), 2 + 256 * 1, {character(house.a), character(house.b)}));
    CHECK(run.occurrences(action::kHouseConflictThreshold).empty());
}

TEST_CASE("feud dispatch: only accepted mediation provides the head and the requested mode") {
    House house;
    REQUIRE(house.world.enable_economy(house.groom_house));
    REQUIRE(house.world.set_initial_treasury(economy::AccountRef::of(house.groom_house), 100'000));
    REQUIRE(house.world.add_opinion(house.a, house.b, Fixed32::from_int(-40), 203));
    REQUIRE(house.world.add_opinion(house.b, house.a, Fixed32::from_int(-40), 203));
    REQUIRE(house.world.set_feud_level(house.a, house.b, FeudLevel::Rivalry, house.world.today()));
    REQUIRE(house.world.set_feud_level(house.b, house.a, FeudLevel::Rivalry, house.world.today()));

    auto mode = FeudMediationMode::Soften;
    std::int32_t param = 1;
    SUBCASE("soften") {}
    SUBCASE("reconcile") {
        mode = FeudMediationMode::Reconcile;
        param = 2;
    }

    Dispatch run(house.world);
    const Command mediation{house.groom_house, cmd::MediateFeud{house.b, house.a, mode}};
    REQUIRE(run.sim.submit(mediation));
    REQUIRE(run.sim.submit(mediation));  // The first one starts the cooldown.
    const auto& tick = run.sim.tick();
    CHECK(tick.external_commands.applied == 1);
    CHECK(tick.external_commands.rejected == 1);
    const auto changes = run.occurrences(action::kReconciled);
    REQUIRE(changes.size() == 1);
    CHECK(changes.front() ==
          Occurrence{.action = action::kReconciled,
                     .root_count = 3,
                     .roots = {character(house.b), character(house.a), dynasty(house.groom_house)},
                     .provided = {character(house.groom), character(house.b), character(house.a)},
                     .param = param});
    CHECK(run.launched(kMediationEvent, character(house.a), param, {character(house.groom)}));
    CHECK(run.launched(kPeaceEvent,
                       dynasty(house.groom_house),
                       param,
                       {character(house.a), character(house.groom), character(house.b)}));
    CHECK(run.occurrences(action::kFeudLevelChanged).empty());
}

TEST_CASE("feud dispatch: a house crosses only thresholds 1 and 3, once per day in either direction") {
    House house;
    Dispatch run(house.world);
    const auto tick = [&](std::vector<Command> commands) {
        const auto count = commands.size();
        run.queue(std::move(commands));
        const auto& report = run.sim.tick();
        CHECK(report.internal_commands.applied == count);
        CHECK(report.internal_commands.rejected == 0);
        return run.occurrences(action::kHouseConflictThreshold);
    };
    const auto expected = [&](std::int32_t count) {
        return std::vector<Occurrence>{{.action = action::kHouseConflictThreshold,
                                        .root_count = 1,
                                        .roots = {dynasty(house.groom_house)},
                                        .param = count}};
    };
    const auto rivalry = FeudLevel::Rivalry;
    const auto cooling = [&](CharacterId from, CharacterId to) {
        return level(from, to, FeudLevel::Cooling, FeudChange::Cooled);
    };

    CHECK(tick({level(house.a, house.b, rivalry), level(house.b, house.a, rivalry)}) == expected(1));
    CHECK(run.launched(kThresholdEvent, dynasty(house.groom_house), 1));
    CHECK(tick({level(house.a, house.c, rivalry)}).empty());
    CHECK(tick({level(house.b, house.c, rivalry), level(house.c, house.b, FeudLevel::Feud)}) == expected(3));
    CHECK(tick({cooling(house.b, house.c), cooling(house.c, house.b)}) == expected(2));
    CHECK(tick({cooling(house.a, house.c), cooling(house.a, house.b), cooling(house.b, house.a)}) ==
          expected(0));

    CHECK(tick({level(house.a, house.b, rivalry),
                level(house.a, house.c, rivalry),
                level(house.b, house.c, rivalry)}) == expected(3));
}