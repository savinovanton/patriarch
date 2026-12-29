#include "pat/sim/army/systems.hpp"

#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/crown_commanders.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/upkeep.hpp"

namespace pat::sim::army {

void install_army_systems(Simulation& simulation) {
    install_army_commander_system(simulation);
    install_army_muster_system(simulation);
    install_army_rebel_system(simulation);
    install_army_movement_system(simulation);
    install_army_battle_system(simulation);
    install_army_supply_system(simulation);
    install_army_siege_system(simulation);
    install_army_ledger_systems(simulation);
    install_army_front_system(simulation);
}

}  // namespace pat::sim::army
