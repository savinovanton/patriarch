#pragma once

namespace pat::sim {
class Simulation;
namespace army {

/// Daily contact between rebels and loyal troops, after movement and before provincial supply.
void install_army_battle_system(Simulation& simulation);

}  // namespace army
}  // namespace pat::sim
