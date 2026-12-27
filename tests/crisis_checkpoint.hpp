#pragma once

#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <utility>

namespace pat::test {

/// Compare both sides of the tick boundary. Pending decisions have not affected
/// the world hash yet and must survive the save in their original order.
inline void restore_crisis_checkpoint(const sim::Simulation& live, sim::Simulation& restored) {
    auto saved = sim::deserialize_save(sim::serialize_save(live.world(), live.pending_internal()));
    REQUIRE_MESSAGE(saved.has_value(), (saved.has_value() ? "" : saved.error().message));
    restored.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    REQUIRE(std::ranges::equal(restored.pending_internal(), live.pending_internal()));
    REQUIRE(restored.world().compute_hash() == live.world().compute_hash());
}

}  // namespace pat::test
