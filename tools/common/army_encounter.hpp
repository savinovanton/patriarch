#pragma once

#include "pat/sim/army/battle.hpp"

namespace pat::tools {

/// The MIL-A2 example from the army model, shared by acceptance tests and the benchmark.
struct FieldEncounter {
    sim::army::Army rebels;
    sim::army::Army crown;
    sim::army::BattleContext context;

    FieldEncounter() {
        rebels.id = 1;
        rebels.owner_kind = sim::army::OwnerKind::Rebels;
        rebels.tag = sim::army::ArmyTag::Insurgents;
        rebels.comp = {300, 0, 0, 1500};
        rebels.quality = 20;
        rebels.experience = 5;
        rebels.morale_x100 = 7000;
        rebels.supply_x100 = 6000;
        crown.id = 2;
        crown.owner_kind = sim::army::OwnerKind::Crown;
        crown.tag = sim::army::ArmyTag::Regular;
        crown.comp = {1800, 200, 0, 0};
        crown.quality = 55;
        crown.experience = 20;
        crown.morale_x100 = 8000;
        crown.supply_x100 = 10000;
        crown.commander = sim::CharacterId(0);
        context.terrain = sim::army::Terrain::Forest;
        context.martial[1] = 10;
    }
};
}  // namespace pat::tools
