#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/events/dev_console.hpp"

#include <doctest/doctest.h>

using namespace pat::sim;
using namespace pat::sim::events;

TEST_CASE("event console rejects ordinary sessions and malformed requests") {
    auto simulation = demo::make_simulation({});
    EventSet set;
    CHECK_FALSE(console_request("set_flag test realm:0", simulation.world(), set, false).error.empty());
    CHECK_FALSE(
        console_request("set_var test realm:0 2147483648", simulation.world(), set, true).error.empty());
    CHECK_FALSE(console_request("set_var test realm:0 1.2junk", simulation.world(), set, true).error.empty());
    CHECK_FALSE(console_request("set_flag test realm:1", simulation.world(), set, true).error.empty());
    CHECK_FALSE(console_request("jump_to_date 1703-02-29", simulation.world(), set, true).error.empty());
    CHECK_FALSE(console_request("jump_to_date 1702-12-31", simulation.world(), set, true).error.empty());
}

TEST_CASE("event console produces replayable developer commands without editing the snapshot") {
    auto simulation = demo::make_simulation({});
    EventSet set;
    const auto request =
        console_request("set_var authored_value dynasty:2 -12.5", simulation.world(), set, true);
    REQUIRE(request.command.has_value());
    CHECK(request.command->actor == kDeveloperActor);
    const auto* variable = std::get_if<cmd::SetEventVariable>(&request.command->payload);
    REQUIRE(variable != nullptr);
    CHECK(variable->scope == Scope{ScopeKind::Dynasty, 2});
    CHECK(variable->key == event_key("authored_value"));
    CHECK(variable->value == pat::core::Fixed64::from_ratio(-25, 2));
    CHECK(simulation.world().event_state().vars.empty());
    const auto clear = console_request("clear_flag authored_flag province:3", simulation.world(), set, true);
    REQUIRE(clear.command.has_value());
    CHECK(std::get<cmd::SetEventFlag>(clear.command->payload).days == 0);
}

TEST_CASE("event console advances through ordinary ticks and distinguishes reload from commands") {
    auto simulation = demo::make_simulation({});
    EventSet set;
    const auto jump = console_request("jump_to_date 1703-01-04", simulation.world(), set, true);
    CHECK(jump.error.empty());
    CHECK(jump.ticks == 3);
    CHECK_FALSE(jump.command.has_value());
    const auto reload = console_request("reload_events", simulation.world(), set, true);
    CHECK(reload.reload);
    CHECK_FALSE(reload.command.has_value());
    CHECK(console_request("dump_queue", simulation.world(), set, true).output == "Queue empty\n");
}
