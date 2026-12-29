#include "pat/sim/army/battle.hpp"

#include <doctest/doctest.h>

#include <limits>

#include "../tools/common/army_encounter.hpp"

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

Army infantry(std::uint32_t size) {
    Army army;
    army.id = 1;
    army.owner_kind = OwnerKind::Crown;
    army.tag = ArmyTag::Regular;
    army.comp[0] = size;
    army.quality = 50;
    army.morale_x100 = 10000;
    army.supply_x100 = 10000;
    return army;
}

const economy::BreakdownNode& term(const economy::Breakdown& tree, std::uint16_t code) {
    const auto index = tree.find(code);
    REQUIRE(index != economy::kNoNode);
    return tree.node(index);
}

void check_tree(const economy::Breakdown& tree, std::uint16_t code, std::int64_t total) {
    CHECK(tree.root().code == code);
    CHECK(tree.total() == total);
    CHECK(tree.children_sum(economy::kRootNode) == total);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
}

}  // namespace

TEST_CASE("army battle MIL-A2: exact power chain, losses, morale and single roll") {
    const auto rules = ArmyRules::defaults();
    const auto [rebels, crown, context] = pat::tools::FieldEncounter{};
    economy::Breakdown a, b, probability;
    const auto estimate = estimate_battle(rules, rebels, crown, context, &a, &b, &probability);
    CHECK(estimate.sides[0].base_power == 1287);
    CHECK(estimate.sides[1].base_power == 2216);
    CHECK(estimate.sides[0].power == 850);
    CHECK(estimate.sides[1].power == 2742);
    CHECK(estimate.sides[1].counter_pm[1] == 892);
    CHECK(estimate.x == -526);
    CHECK(estimate.p_win_pm == 30);
    check_tree(a, battle_term::kPower, 850);
    check_tree(b, battle_term::kPower, 2742);
    check_tree(probability, battle_term::kProbability, 30);
    CHECK(term(a, battle_term::kInfantry).value == 306);
    CHECK(term(a, battle_term::kIrregular).value == 981);
    CHECK(term(a, battle_term::kQuality).value == -155);
    CHECK(term(a, battle_term::kSupply).factor_permille == 880);
    CHECK(term(probability, battle_term::kProbabilityClamp).value == 11);
    const auto report =
        resolve_battle(rules, rebels, crown, context, 877'300'412, {ProvinceId(3), ProvinceId(4)});
    CHECK(report.winner_side == 1);
    CHECK(report.roll == 412);
    CHECK(report.retreat_to == ProvinceId(3));
    CHECK(report.sides[0].losses == Composition{78, 0, 0, 471});
    CHECK(report.sides[1].losses == Composition{100, 12, 0, 0});
    CHECK(report.sides[0].morale_after == 3185);
    CHECK(report.sides[1].morale_after == 8500);
    CHECK(report.sides[1].fate == CommanderFate::Unharmed);
    battle_losses_breakdown(report.sides[0], a);
    check_tree(a, battle_term::kLosses, 549);
    CHECK(term(a, battle_term::kIrregularLoss).value == 471);
}

TEST_CASE("army battle probability: equal, 2:1, symmetry and caps") {
    const auto rules = ArmyRules::defaults();
    const auto unit = infantry(1000);
    const auto equal = estimate_battle(rules, unit, unit, {});
    CHECK(equal.x == 0);
    CHECK(equal.p_win_pm == 500);
    for (const auto size : {1100U, 1500U, 2000U, 3000U, 40000U}) {
        CAPTURE(size);
        const auto stronger = infantry(size);
        const auto forward = estimate_battle(rules, stronger, unit, {});
        const auto reverse = estimate_battle(rules, unit, stronger, {});
        CHECK(forward.x == -reverse.x);
        CHECK(forward.p_win_pm + reverse.p_win_pm == 1000);
    }
    const auto twice = estimate_battle(rules, infantry(2000), unit, {});
    CHECK(twice.x == 333);
    CHECK(twice.p_win_pm == 925);
    CHECK(estimate_battle(rules, infantry(3000), unit, {}).p_win_pm == 970);
    CHECK(estimate_battle(rules, unit, infantry(3000), {}).p_win_pm == 30);
    CHECK(resolve_battle(rules, unit, unit, {}, 499, {}).winner_side == 0);
    CHECK(resolve_battle(rules, unit, unit, {}, 500, {}).winner_side == 1);
}

TEST_CASE("army battle counter sum truncates once toward zero and no commander ignores martial") {
    const auto rules = ArmyRules::defaults();
    auto cavalry = infantry(0);
    cavalry.comp[1] = 1000;
    auto enemy = infantry(1);
    enemy.comp[1] = 1;
    enemy.comp[2] = 1;
    BattleContext context;
    context.terrain = Terrain::Forest;
    context.martial[0] = 20;
    const auto report = estimate_battle(rules, cavalry, enemy, context);
    CHECK(report.sides[0].counter_pm[1] == 984);
    CHECK(report.sides[0].base_power == 1476);
    CHECK(report.sides[0].mult_pm[static_cast<std::size_t>(BattleMult::Commander)] == 1000);
    cavalry.commander = CharacterId(1);
    CHECK(estimate_battle(rules, cavalry, enemy, context).sides[0].mult_pm[6] == 1200);
}

TEST_CASE("army battle fate uses loser d1 and winner d2 from the supplied roll") {
    const auto rules = ArmyRules::defaults();
    auto a = infantry(1000), b = infantry(1000);
    a.commander = CharacterId(1);
    b.commander = CharacterId(2);
    const std::array<ProvinceId, 2> routes{ProvinceId(3), ProvinceId(4)};
    const auto killed = resolve_battle(rules, a, b, {}, 49'000, routes);
    CHECK(killed.sides[0].fate == CommanderFate::Killed);
    CHECK(killed.sides[1].fate == CommanderFate::Killed);
    const auto wounded = resolve_battle(rules, a, b, {}, 5'050'000, routes);
    CHECK(wounded.sides[0].fate == CommanderFate::Wounded);
    CHECK(wounded.sides[1].fate == CommanderFate::Wounded);
    const auto safe = resolve_battle(rules, a, b, {}, 35'200'000, routes);
    CHECK(safe.sides[0].fate == CommanderFate::Unharmed);
    CHECK(safe.sides[1].fate == CommanderFate::Unharmed);
    const auto reversed = resolve_battle(rules, a, b, {}, 5'050'500, routes);
    CHECK(reversed.winner_side == 1);
    CHECK(reversed.sides[0].fate == CommanderFate::Wounded);
    CHECK(reversed.sides[1].fate == CommanderFate::Wounded);
    a.commander = {};
    CHECK(resolve_battle(rules, a, b, {}, 0, routes).sides[0].fate == CommanderFate::Unharmed);
}

TEST_CASE("army battle casualties: cap, blocked retreat, dissolution and morale clamp") {
    auto rules = ArmyRules::defaults();
    const auto a = infantry(1000), b = infantry(1000);
    const auto blocked = resolve_battle(rules, a, b, {}, 0, {});
    CHECK(army_size(blocked.sides[0].losses) == 120);
    CHECK(army_size(blocked.sides[1].losses) == 440);
    CHECK(blocked.sides[0].morale_after == 10000);
    CHECK(blocked.sides[1].morale_after == 0);
    CHECK_FALSE(blocked.retreat_to.valid());
    rules.limits_min_size = 900;
    const auto small = resolve_battle(rules, a, b, {}, 0, {ProvinceId(3), ProvinceId(4)});
    CHECK(army_size(small.sides[1].losses) == 200);
    CHECK_FALSE(small.retreat_to.valid());
    auto levy = b;
    levy.tag = ArmyTag::Levy;
    rules.levy_min_size = 100;
    const auto levy_retreat = resolve_battle(rules, a, levy, {}, 0, {ProvinceId(3), ProvinceId(4)});
    CHECK(levy_retreat.retreat_to == ProvinceId(4));
    rules.battle_max_loss = 100;
    const auto capped = resolve_battle(rules, a, b, {}, 0, {ProvinceId(3), ProvinceId(4)});
    CHECK(army_size(capped.sides[0].losses) == 100);
    CHECK(army_size(capped.sides[1].losses) == 100);
    rules.battle_no_retreat_extra_loss_pm = 1000;
    const auto destroyed = resolve_battle(rules, a, b, {}, 0, {});
    CHECK(destroyed.sides[1].losses == b.comp);
    CHECK_FALSE(destroyed.retreat_to.valid());
}

TEST_CASE("army battle stored explanations retain aggregate base, final power and marginal factors") {
    auto rules = ArmyRules::defaults();
    auto a = infantry(1000), b = infantry(1000);
    a.commander = CharacterId(1);
    BattleContext context;
    context.martial[0] = 20;
    context.sally_power = 75;
    const auto report = resolve_battle(rules, a, b, context, 0, {ProvinceId(3), ProvinceId(4)});
    economy::Breakdown power, probability;
    battle_power_breakdown(report.sides[0], power);
    battle_probability_breakdown(report, probability);
    check_tree(power, battle_term::kPower, 1275);
    check_tree(probability, battle_term::kProbability, report.p_win_pm);
    CHECK(term(power, battle_term::kBase).value == 1000);
    CHECK(term(power, battle_term::kCommander).value == 200);
    CHECK(term(power, battle_term::kSally).value == 75);
    const auto factors = battle_deciding_factors(report);
    CHECK(factors[0].code == battle_term::kCommander);
    CHECK(factors[0].contribution == 200);
    CHECK(factors[1].code == battle_term::kSally);
    CHECK(factors[1].contribution == 75);
    rules.branches[0].cv = 10000;
    rules.battle_commander_gain = 0;
    CHECK(estimate_battle(rules, a, b, context).sides[0].power != report.sides[0].power);
    economy::Breakdown historical;
    battle_power_breakdown(report.sides[0], historical);
    CHECK(historical == power);
}

TEST_CASE("army battle degenerate and wide inputs remain bounded") {
    const auto rules = ArmyRules::defaults();
    auto tiny = infantry(0);
    tiny.comp[3] = 1;
    const auto zero = estimate_battle(rules, tiny, tiny, {});
    CHECK(zero.sides[0].power == 0);
    CHECK(zero.x == 0);
    CHECK(zero.p_win_pm == 500);
    const auto empty =
        resolve_battle(rules, infantry(0), infantry(0), {}, std::numeric_limits<std::uint64_t>::max(), {});
    CHECK_FALSE(empty.retreat_to.valid());
    CHECK(army_size(empty.sides[0].losses) == 0);
    auto wide = infantry(0);
    wide.comp.fill(std::numeric_limits<std::uint32_t>::max());
    const auto equal = estimate_battle(rules, wide, wide, {});
    CHECK(equal.sides[0].power > 0);
    CHECK(equal.x == 0);
    CHECK(equal.p_win_pm == 500);
    BattleContext context;
    context.sally_power = std::numeric_limits<std::int64_t>::max();
    economy::Breakdown power;
    const auto saturated = estimate_battle(rules, infantry(1000), infantry(1000), context, &power);
    CHECK(saturated.sides[0].power == std::numeric_limits<std::int64_t>::max());
    CHECK(saturated.x == 999);
    CHECK(saturated.p_win_pm == 970);
    check_tree(power, battle_term::kPower, saturated.sides[0].power);
}
