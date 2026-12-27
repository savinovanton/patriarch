#pragma once

#include "pat/sim/command_log.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstddef>

namespace pat::test {

/// Resume at the next unprocessed date. Pending internal orders came from the
/// save, and later internal decisions must be produced by the systems themselves.
inline std::size_t replay_saved_day(sim::Simulation& resumed, const sim::CommandLog& log) {
    const auto day = resumed.next_tick_date();
    const auto orders = log.external_commands_on(day);
    for (const auto& order : orders)
        REQUIRE(resumed.submit(order));
    const auto& tick = resumed.tick();
    REQUIRE(tick.date == day);
    REQUIRE(tick.external_commands.applied == orders.size());
    CHECK(tick.external_commands.rejected == 0);
    return orders.size();
}

}  // namespace pat::test
