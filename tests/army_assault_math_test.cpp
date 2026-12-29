#include "pat/sim/army/battle.hpp"

#include <doctest/doctest.h>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

struct AssaultEncounter {
    Army attackers;
    Army garrison;
    BattleContext context;

    AssaultEncounter() {
        attackers.id = 1;
        attackers.owner_kind = OwnerKind::Crown;
        attackers.tag = ArmyTag::Regular;
        attackers.comp = {2400, 0, 100, 0};
        attackers.quality = 55;
        attackers.experience = 10;
        attackers.morale_x100 = 9000;
        attackers.supply_x100 = 10000;
        attackers.commander = CharacterId(0);
        garrison.owner_kind = OwnerKind::Rebels;
        garrison.tag = ArmyTag::Insurgents;
        garrison.comp = {100, 0, 0, 300};
        garrison.quality = 20;
        garrison.experience = 5;
        garrison.morale_x100 = 7000;
        garrison.supply_x100 = 10000;
        context.martial[0] = 10;
        context.fort_level[1] = 2;
        context.wall_pm[1] = 600;
        context.assault = true;
    }
};

}  // namespace

TEST_CASE("army assault MIL-A4: breached walls preserve the exact battle chain and scaled losses") {
    const auto rules = ArmyRules::defaults();
    const auto [attackers, garrison, context] = AssaultEncounter{};
    economy::Breakdown attacker_power, defender_power, probability;
    const auto estimate =
        estimate_battle(rules, attackers, garrison, context, &attacker_power, &defender_power, &probability);
    CHECK(estimate.kind == BattleKind::Assault);
    CHECK(estimate.sides[0].power == 3246);
    CHECK(estimate.sides[1].power == 221);
    CHECK(estimate.sides[1].mult_pm[static_cast<std::size_t>(BattleMult::Fortification)] == 1180);
    CHECK(estimate.x == 872);
    CHECK(estimate.p_win_pm == 970);
    CHECK(attacker_power.total() == 3246);
    CHECK(defender_power.total() == 221);
    CHECK(probability.total() == 970);
    CHECK(attacker_power.is_consistent());
    CHECK(defender_power.is_consistent());
    CHECK(probability.is_consistent());
    CHECK(assault_loss_multiplier(rules, context.wall_pm[1]) == 2600);
    const auto report = resolve_battle(rules, attackers, garrison, context, 877'300'412, {});
    CHECK(report.kind == BattleKind::Assault);
    CHECK(report.winner_side == 0);
    CHECK(report.roll == 412);
    CHECK(report.sides[0].losses == Composition{93, 0, 4, 0});
    CHECK(report.sides[1].losses == Composition{83, 0, 0, 297});
    CHECK(army_size(report.sides[0].losses) == 97);
    CHECK(army_size(report.sides[1].losses) == 380);
    CHECK(report.sides[0].fate == CommanderFate::Unharmed);
    CHECK(report.sides[1].morale_after == 2320);
    CHECK_FALSE(report.retreat_to.valid());
}

TEST_CASE("army assault MIL-A4: intact walls without artillery cost 129 attackers") {
    const auto rules = ArmyRules::defaults();
    auto [attackers, garrison, context] = AssaultEncounter{};
    attackers.comp[static_cast<std::size_t>(Branch::Artillery)] = 0;
    context.wall_pm[1] = 1000;
    const auto report = resolve_battle(rules, attackers, garrison, context, 877'300'412, {});
    CHECK(report.sides[0].power == 2902);
    CHECK(report.sides[1].power == 245);
    CHECK(report.sides[1].mult_pm[static_cast<std::size_t>(BattleMult::Fortification)] == 1300);
    CHECK(report.p_win_pm == 970);
    CHECK(assault_loss_multiplier(rules, context.wall_pm[1]) == 3000);
    CHECK(report.winner_side == 0);
    CHECK(report.sides[0].losses == Composition{129, 0, 0, 0});
    CHECK(army_size(report.sides[1].losses) == 380);
    CHECK_FALSE(report.retreat_to.valid());
}

TEST_CASE("army assault uses the supplied outcome and fate digits without retreat penalties") {
    const auto rules = ArmyRules::defaults();
    const auto [attackers, garrison, context] = AssaultEncounter{};
    const std::array<ProvinceId, 2> routes{ProvinceId(3), ProvinceId(4)};
    const auto won = resolve_battle(rules, attackers, garrison, context, 877'300'969, routes);
    const auto lost = resolve_battle(rules, attackers, garrison, context, 50'006'970, routes);
    CHECK(won.winner_side == 0);
    CHECK(lost.winner_side == 1);
    CHECK(lost.roll == 970);
    CHECK(army_size(lost.sides[0].losses) == 162);
    CHECK(army_size(lost.sides[1].losses) == 232);
    CHECK(lost.sides[0].morale_after == 7500);  // A repulsed assault costs exactly 15 morale.
    CHECK(lost.sides[0].fate == CommanderFate::Wounded);
    CHECK_FALSE(won.retreat_to.valid());
    CHECK_FALSE(lost.retreat_to.valid());
    const auto blocked = resolve_battle(rules, attackers, garrison, context, 50'006'970, {});
    CHECK(blocked.sides[0].losses == lost.sides[0].losses);
    CHECK(blocked.sides[0].morale_after == lost.sides[0].morale_after);
    CHECK(blocked.sides[0].fate == lost.sides[0].fate);
}

TEST_CASE("army assault multiplier follows balance and clamps walls and applies the final casualty cap") {
    auto rules = ArmyRules::defaults();
    CHECK(assault_loss_multiplier(rules, -1) == 2000);
    CHECK(assault_loss_multiplier(rules, 1001) == 3000);
    rules.siege_assault_loss_base = 2500;
    CHECK(assault_loss_multiplier(rules, 600) == 3100);
    rules.battle_max_loss = 30;
    const auto [attackers, garrison, context] = AssaultEncounter{};
    const auto report = resolve_battle(rules, attackers, garrison, context, 412, {});
    CHECK(army_size(report.sides[0].losses) == 75);
    CHECK(army_size(report.sides[1].losses) == 12);
}
