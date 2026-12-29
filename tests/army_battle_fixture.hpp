#pragma once

#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/supply.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

#include "army_route_fixture.hpp"

namespace pat::test::army {

// Unequal armies always favour the stronger side in these fixtures. Equal forces retain 500/1000.
inline void decisive(MovementFixture& f) {
    auto rules = std::make_shared<ArmyRules>(*f.config.army_rules);
    rules->battle_p_min = 0;
    rules->battle_p_max = 1000;
    rules->sigmoid.fill(1000);
    rules->sigmoid.front() = 500;
    f.config.army_rules = std::move(rules);
}

inline void install_battle(Simulation& simulation, bool supply = false) {
    install_army_muster_system(simulation);
    install_army_movement_system(simulation);
    install_army_battle_system(simulation);
    if (supply)
        install_army_supply_system(simulation);
}

inline ArmyId add_rebels(MovementFixture& fixture, ProvinceId province, std::uint32_t size = 2000) {
    auto row = *fixture.world.find_army(fixture.id);
    row.owner_kind = OwnerKind::Rebels;
    row.owner = {};
    row.tag = ArmyTag::Insurgents;
    row.commander = {};
    // The source regiment may be marching or deployed on the northern front.
    row.pos_kind = PosKind::InProvince;
    row.to = {};
    row.arrive_on = kNoDate;
    row.front = 0;
    row.home = row.province = province;
    row.comp = {size, 0, 0, 0};
    const auto created = fixture.world.create_army(row);
    REQUIRE(created);
    return *created;
}

inline const cmd::ResolveBattle* pending_battle(const Simulation& simulation) {
    const auto pending = simulation.pending_internal();
    const auto found = std::ranges::find_if(pending, [](const Command& command) {
        return std::holds_alternative<cmd::ResolveBattle>(command.payload);
    });
    return found == pending.end() ? nullptr : &std::get<cmd::ResolveBattle>(found->payload);
}

}  // namespace pat::test::army
