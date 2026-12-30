#pragma once

#include <cstdint>
#include <limits>

namespace pat::sim {
class Simulation;
namespace army {

/// Economy incident ids start at zero and the counter cannot advance past UINT32_MAX.
/// This value can therefore only refer to an explicitly authored historical uprising.
inline constexpr std::uint32_t kHistoricalUprising = std::numeric_limits<std::uint32_t>::max();

/// Consume the economy incident cursor and react to suppression on the command boundary.
void install_army_rebel_system(Simulation&);

/// Plan orders for surviving field forces after battle, movement, supply and siege receipts.
void install_army_rebel_orders(Simulation&);

}  // namespace army
}  // namespace pat::sim
