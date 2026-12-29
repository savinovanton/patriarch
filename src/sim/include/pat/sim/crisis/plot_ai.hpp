#pragma once

#include "pat/sim/command.hpp"

#include <cstdint>
#include <vector>

namespace pat::sim {

class World;
struct TickContext;
namespace cmd {
struct SetStance;
}

namespace crisis {

/// Pure monthly political orders for the projected stance. Never acts for the player.
/// Managed houses may use these proposals through the dynasty AI command sink.
/// Optional strength belongs to the selected StartPlot and uses the action search's visibility.
[[nodiscard]] std::vector<Command> stance_actions(const World& world,
                                                  const CommandContent& content,
                                                  const cmd::SetStance& snapshot,
                                                  std::int32_t* start_strength_x100 = nullptr);

/// Queues the monthly stance orders after its stance update.
void consider_plot(World& world, TickContext& context, const cmd::SetStance& snapshot);

}  // namespace crisis
}  // namespace pat::sim
