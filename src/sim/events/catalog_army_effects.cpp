#include "pat/sim/army/rules.hpp"
#include "pat/sim/events/army_effects.hpp"
#include "pat/sim/events/army_triggers.hpp"

namespace pat::sim::events {
void register_army_effects(Catalog& c) {
    constexpr ScopeMask province = scope_bit(ScopeKind::Province);
    constexpr ScopeMask dynasty = scope_bit(ScopeKind::Dynasty);
    constexpr ScopeMask realm = scope_bit(ScopeKind::Realm);
    const std::vector<std::string> branches(army::kBranchNames.begin(), army::kBranchNames.end());

    add_effect(c,
               kEffSpawnInsurgents,
               "spawn_insurgents",
               province,
               "spawn_insurgents = { size = 800 capture_fortress = yes }",
               {arg_number("size"), arg_bool("capture_fortress")});
    add_effect(c,
               kEffRaiseTroops,
               "raise_troops",
               dynasty | realm,
               "raise_troops = { province = scope:estate branch = infantry count = 1000 tag = regular }",
               {arg_scope("province", ScopeKind::Province),
                arg_enum("branch", branches),
                arg_number("count"),
                arg_enum("tag", {"regular", "levy", "guard"})});
    add_effect(
        c, kEffDisbandTroops, "disband_troops", province, "disband_troops = rebels", {army_owner_argument()});
    add_effect(c,
               kEffAdjustArmyMorale,
               "adjust_army_morale",
               province | dynasty,
               "adjust_army_morale = 5",
               {arg_number("delta")});
    add_effect(c,
               kEffAdjustArmySupply,
               "adjust_army_supply",
               province | dynasty,
               "adjust_army_supply = -10",
               {arg_number("delta")});
    add_effect(c,
               kEffKillTroops,
               "kill_troops",
               province | dynasty,
               "kill_troops = 50",
               {arg_number("fraction_pm")});
    add_effect(c,
               kEffSetFrontState,
               "set_front_state",
               realm,
               "set_front_state = war",
               {arg_enum("state", {"peace", "tension", "war", "truce"})});
    add_effect(c,
               kEffAdjustFrontPressure,
               "adjust_front_pressure",
               realm,
               "adjust_front_pressure = 4",
               {arg_number("delta")});
    add_effect(c,
               kEffAdjustFrontEnemy,
               "adjust_front_enemy",
               realm,
               "adjust_front_enemy = -3",
               {arg_number("delta")});
    add_effect(c,
               kEffSetFortress,
               "set_fortress",
               province,
               "set_fortress = { level = 2 holder = owner garrison = 500 stores = 60 }",
               {arg_number("level"),
                arg_enum("holder", {"owner", "rebels"}),
                arg_number("garrison"),
                arg_number("stores")});
}
}  // namespace pat::sim::events
