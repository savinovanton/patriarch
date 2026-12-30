#include "pat/sim/events/army_triggers.hpp"

namespace pat::sim::events {

ArgSpec army_owner_argument() {
    return arg_enum("owner", {"crown", "dynasty", "rebels", "any"});
}
void register_army_triggers(Catalog& c) {
    constexpr auto kP = scope_bit(ScopeKind::Province);
    constexpr auto kD = scope_bit(ScopeKind::Dynasty);
    constexpr auto kC = scope_bit(ScopeKind::Character);
    constexpr auto kR = scope_bit(ScopeKind::Realm);
    add_value(c, kValArmiesInProvince, "armies_in_province", kP, "armies_in_province >= 2");
    add_value(c,
              kValTroopsInProvince,
              "troops_in_province",
              kP,
              "troops_in_province = { owner = crown value >= 1000 }",
              {army_owner_argument()});
    add_predicate(c, kTrigHasRebels, "has_rebels", kP, "has_rebels = yes");
    add_value(c, kValRebelStrength, "rebel_strength", kP, "rebel_strength >= 1000");
    add_value(c, kValFortressLevel, "fortress_level", kP, "fortress_level >= 1");
    add_predicate(
        c, kTrigFortressHeldByRebels, "fortress_held_by_rebels", kP, "fortress_held_by_rebels = yes");
    add_predicate(c, kTrigUnderSiege, "under_siege", kP, "under_siege = yes");
    add_value(c, kValTerrain, "terrain", kP, "terrain = 3");
    add_value(c, kValDaysSinceBattle, "days_since_battle", kP, "days_since_battle <= 30");
    add_value(c, kValDynastyTroops, "dynasty_troops", kD, "dynasty_troops >= 1000");
    add_value(c, kValDynastyArmies, "dynasty_armies", kD, "dynasty_armies >= 1");
    add_value(c, kValArmyMoraleMin, "army_morale_min", kD, "army_morale_min >= 60");
    add_value(c, kValArmyArrears, "army_arrears", kD, "army_arrears >= 2");
    add_value(c, kValFrontContingent, "front_contingent", kD, "front_contingent >= 1000");
    add_value(c, kValManpowerReserve, "manpower_reserve", kD, "manpower_reserve >= 1000");
    add_predicate(c, kTrigCommandsArmy, "commands_army", kC, "commands_army = yes");
    add_value(c, kValCommanderArmySize, "commander_army_size", kC, "commander_army_size >= 1000");
    add_value(c, kValCommanderVictories, "commander_victories", kC, "commander_victories >= 1");
    add_value(c, kValFrontState, "front_state", kR, "front_state = 3");
    add_value(c, kValFrontPressure, "front_pressure", kR, "front_pressure >= 80");
    add_value(c, kValFrontFatigue, "front_fatigue", kR, "front_fatigue >= 50");
    add_value(c, kValFrontEnemy, "front_enemy", kR, "front_enemy >= 50");
    add_value(c, kValGuardSize, "guard_size", kR, "guard_size >= 2000");
    add_value(c, kValGuardMorale, "guard_morale", kR, "guard_morale >= 70");
    add_value(c, kValCrownManpower, "crown_manpower", kR, "crown_manpower >= 1000");
}

}  // namespace pat::sim::events
