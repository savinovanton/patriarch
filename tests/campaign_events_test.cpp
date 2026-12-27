#include "pat/content/scenario_content.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <string>
#include <utility>
#include <variant>

#include "../src/content/campaign_events.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::events;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr Scope kRealm{ScopeKind::Realm, 0};

TEST_CASE("campaign opening events: apply flags and dispatch the realm event on the start date") {
    pat::content::ScenarioDefinition definition;
    definition.flags = {{"test.fuse", 1}};
    definition.start_events = {"test.opening"};
    auto set = std::make_shared<EventSet>();
    EventDef event;
    event.id = definition.start_events.front();
    event.key = event_key(event.id);
    event.scope = kRealm.kind;
    set->events.push_back(event);

    World world(kStart, 7);
    auto pending = pat::content::detail::opening_events(definition, world, *set);
    REQUIRE(pending.has_value());
    REQUIRE(pending.value().size() == 1);
    CHECK(world.has_event_flag(kRealm, event_key("test.fuse")));
    CHECK_FALSE(pending.value().front().actor.valid());
    const auto* fire = std::get_if<cmd::FireEvent>(&pending.value().front().payload);
    REQUIRE(fire != nullptr);
    CHECK_FALSE(fire->force);

    Simulation simulation(World(kStart, 7), {.process_start_date = true});
    const auto dispatcher = install_event_systems(simulation, set, Catalog::engine());
    simulation.restore_state(std::move(world), std::move(pending).value());
    const auto& tick = simulation.tick();
    CHECK(tick.date == kStart);
    CHECK(tick.internal_commands.applied == 1);
    REQUIRE(dispatcher->launches().size() == 1);
    CHECK(dispatcher->launches().front().key == event.key);
    CHECK(dispatcher->launches().front().scope == kRealm);
    (void)simulation.tick();
    CHECK(dispatcher->launches().empty());
}

TEST_CASE("campaign opening events: unsupported roots leave the candidate untouched") {
    pat::content::ScenarioDefinition definition;
    definition.file = "scenarios/m1/scenario.pd";
    World world(kStart, 7);
    const auto before = world.compute_hash();
    EventSet set;
    auto empty = pat::content::detail::opening_events(definition, world, set);
    REQUIRE(empty.has_value());
    CHECK(empty.value().empty());
    CHECK(world.compute_hash() == before);

    definition.flags = {{"test.fuse", 1}};
    definition.start_events = {"test.opening"};
    EventDef event;
    event.id = definition.start_events.front();
    event.key = event_key(event.id);
    event.scope = ScopeKind::Dynasty;
    set.events.push_back(event);
    const auto invalid = pat::content::detail::opening_events(definition, world, set);
    REQUIRE_FALSE(invalid.has_value());
    CHECK(invalid.error().message.find(definition.file) != std::string::npos);
    CHECK(invalid.error().message.find("dynasty target") != std::string::npos);
    CHECK(world.compute_hash() == before);
}

}  // namespace
