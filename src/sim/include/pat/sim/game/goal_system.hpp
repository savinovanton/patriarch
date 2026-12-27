#pragma once

#include "pat/sim/system.hpp"

#include <memory>

namespace pat::sim::game {

/// Register once, after game.score and before events.dispatch.
[[nodiscard]] std::unique_ptr<System> make_goals_system();

/// Check extinction and the scenario's final date after game.goals, before events.dispatch.
[[nodiscard]] std::unique_ptr<System> make_game_end_system();

/// Commit outcomes on their actual day, including both slots on a monthly goal boundary.
void commit_goal_results(World& world, TickContext& tick, CommandLog& log, ApplyStats& internal);

}  // namespace pat::sim::game
