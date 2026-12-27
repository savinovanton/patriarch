#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/command.hpp"

#include <vector>

namespace pat::content {

struct ScenarioDefinition;

namespace detail {

/// Applies the manifest's global flags to the candidate world and prepares its pending internal
/// commands for tick one. The candidate is discarded if setup fails.
[[nodiscard]] core::Result<std::vector<sim::Command>>
opening_events(const ScenarioDefinition& definition, sim::World& world, const sim::events::EventSet& set);

}  // namespace detail
}  // namespace pat::content
