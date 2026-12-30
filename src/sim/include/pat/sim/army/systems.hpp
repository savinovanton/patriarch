#pragma once

namespace pat::sim {
class Simulation;
namespace army {

/// Fixed order for the daily military systems, payroll and front. Install after
/// court appointments and before the monthly crisis review. Decisions run later.
void install_army_systems(Simulation& simulation);

}  // namespace army
}  // namespace pat::sim
