#pragma once

#include "pat/sim/system.hpp"

#include <memory>

namespace pat::sim::game {

/// Register once, after game.score and before events.dispatch.
[[nodiscard]] std::unique_ptr<System> make_goals_system();

/// Resolve both slots at their actual monthly deadline, then publish the outcome of the primary.
void commit_goal_results(World& world, TickContext& tick, CommandLog& log, ApplyStats& internal);

}  // namespace pat::sim::game
