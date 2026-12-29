#pragma once

namespace pat::sim {
class Simulation;
namespace army {

/// Consume the economy incident cursor and react to suppression on the command boundary.
void install_army_rebel_system(Simulation&);

/// Plan orders for surviving field forces after battle, movement, supply and siege receipts.
void install_army_rebel_orders(Simulation&);

}  // namespace army
}  // namespace pat::sim
