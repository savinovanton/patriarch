#pragma once

namespace pat::sim {

class World;
struct TickContext;
namespace cmd {
struct SetStance;
}

namespace crisis {

/// Queues a house's monthly plot orders after its stance update.
void consider_plot(World& world, TickContext& context, const cmd::SetStance& snapshot);

}  // namespace crisis
}  // namespace pat::sim
