#pragma once

namespace pat::sim {
class Simulation;
namespace army {

/// Opt-in daily replacement of vacant crown commands; guard vacancies are filled first.
/// Clears deceased commanders of house armies, without automatically replacing them.
void install_army_commander_system(Simulation& simulation);

}  // namespace army
}  // namespace pat::sim
