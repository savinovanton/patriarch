#include "pat/core/assert.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/siege_terms.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace pat::sim::army {
namespace {

std::int64_t scale(std::int64_t value, std::int64_t factor) noexcept {
    return economy::checked_mul_div(std::max<std::int64_t>(0, value), std::max<std::int64_t>(0, factor), 1000)
        .value_or(std::numeric_limits<std::int64_t>::max());
}

std::int32_t ratio(std::int64_t numerator, std::uint64_t denominator) noexcept {
    if (denominator == 0)
        return 500;
    return static_cast<std::int32_t>(
        economy::detail::mul_div_u64(static_cast<std::uint64_t>(numerator), 1000, denominator)
            .value_or(1000));
}

std::int64_t chain(std::int64_t base, const std::array<std::int32_t, kBattleMultCount>& factors) noexcept {
    for (const auto factor : factors)
        base = scale(base, factor);
    return base;
}

void power_tree(const BattleSide& side,
                economy::Breakdown& tree,
                const std::array<std::int64_t, kBranchCount>* branches = nullptr) {
    using economy::kRootNode;
    tree.begin(battle_term::kPower, economy::Unit::Score, side.power);
    if (branches != nullptr) {
        for (std::size_t k = 0; k < kBranchCount; ++k)
            tree.add_term(kRootNode,
                          static_cast<std::uint16_t>(battle_term::kInfantry + k),
                          (*branches)[k],
                          side.counter_pm[k]);
    } else {
        tree.add_term(kRootNode, battle_term::kBase, side.base_power);
    }
    auto power = side.base_power;
    for (std::size_t k = 0; k < kBattleMultCount; ++k) {
        const auto next = scale(power, side.mult_pm[k]);
        tree.add_step(
            kRootNode, static_cast<std::uint16_t>(battle_term::kQuality + k), power, next, side.mult_pm[k]);
        power = next;
    }
    // The ring stores final power and all seven factors, so the additive sally is recoverable.
    if (side.power != power)
        tree.add_step(kRootNode, battle_term::kSally, power, side.power);
    PAT_ASSERT(tree.is_consistent(), "battle power breakdown is inconsistent");
}

void probability_tree(const BattleReport& report,
                      std::int32_t raw,
                      economy::Breakdown& tree,
                      int assault_multiplier = 0) {
    using economy::kRootNode;
    tree.begin(assault_multiplier ? siege_term::kAssault : battle_term::kProbability,
               economy::Unit::Permille,
               report.p_win_pm);
    const auto advantage = tree.add_term(kRootNode, battle_term::kAdvantage, report.x);
    if (assault_multiplier) {
        // Signed shares use the same permille as the root. Assign the rounding
        // remainder to the defenders so the two shares reproduce the exact advantage.
        const auto attack = (1000 + report.x) / 2;
        tree.add_term(advantage, battle_term::kPower, attack);
        tree.add_term(advantage, battle_term::kPower, report.x - attack);
        tree.add_term(kRootNode, siege_term::kAssaultMultiplier, 0, assault_multiplier);
    }
    tree.add_step(kRootNode, battle_term::kSigmoid, report.x, raw);
    tree.add_step(kRootNode, battle_term::kProbabilityClamp, raw, report.p_win_pm);
    PAT_ASSERT(tree.is_consistent(), "battle probability breakdown is inconsistent");
}

BattleSide strength(const ArmyRules& rules,
                    const Army& army,
                    const Army& enemy,
                    const BattleContext& context,
                    std::size_t index,
                    economy::Breakdown* breakdown) {
    const auto terrain =
        std::clamp<std::size_t>(static_cast<std::size_t>(context.terrain), 1, kTerrainCount) - 1;
    const auto counter_class =
        std::min<std::size_t>(static_cast<std::size_t>(rules.terrains[terrain].counter_class), 1);
    const auto enemy_size = army_size(enemy.comp);
    std::array<std::int64_t, kBranchCount> shares{}, branches{};
    if (enemy_size != 0) {
        for (std::size_t k = 0; k < kBranchCount; ++k)
            shares[k] = static_cast<std::int64_t>(std::uint64_t{enemy.comp[k]} * 1000 / enemy_size);
    }
    BattleSide side;
    side.army = army.id;
    side.owner_kind = army.owner_kind;
    side.owner = army.owner;
    side.commander = army.commander;
    side.comp_before = army.comp;
    side.morale_before = std::clamp(army.morale_x100, 0, kMaxMoraleX100);
    side.morale_after = side.morale_before;
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        std::int64_t adjustment = 0;
        for (std::size_t j = 0; j < kBranchCount; ++j)
            adjustment += shares[j] * (std::int64_t{rules.counter[counter_class][k][j]} - 1000);
        side.counter_pm[k] = static_cast<std::int32_t>(
            std::clamp<std::int64_t>(1000 + adjustment / 1000, 0, std::numeric_limits<std::int32_t>::max()));
        branches[k] = scale(scale(army.comp[k], rules.branches[k].cv), side.counter_pm[k]);
        side.base_power = economy::saturating_add(side.base_power, branches[k]);
    }
    const auto martial = army.commander.valid() ? std::clamp(context.martial[index], 0, 20) : 0;
    const auto fort = std::clamp(context.fort_level[index], 0, static_cast<int>(kMaxFortressLevel));
    const auto wall = std::clamp(context.wall_pm[index], 0, static_cast<int>(kMaxWallPm));
    side.mult_pm = {
        rules.battle_quality_base + rules.battle_quality_factor * std::min<int>(army.quality, kMaxQuality),
        rules.battle_experience_base + std::min<int>(army.experience, kMaxQuality),
        rules.battle_morale_base + side.morale_before / 20,
        rules.battle_supply_base + std::clamp(army.supply_x100, 0, kMaxMoraleX100) * 3 / 100,
        index == 1 ? rules.terrains[terrain].defence_pm : 1000,
        static_cast<std::int32_t>(1000 + std::int64_t{rules.battle_fort_bonus} * fort * wall / 1000),
        static_cast<std::int32_t>(1000 + std::int64_t{rules.battle_commander_gain} * martial /
                                             (martial + std::max(1, rules.battle_commander_pivot)))};
    side.power = chain(side.base_power, side.mult_pm);
    if (index == 0)
        side.power = economy::saturating_add(side.power, std::max<std::int64_t>(0, context.sally_power));
    if (breakdown != nullptr)
        power_tree(side, *breakdown, &branches);
    return side;
}

std::int32_t sigmoid(const ArmyRules& rules, std::int32_t x) noexcept {
    const auto magnitude = std::abs(x);
    const auto slot = static_cast<std::size_t>(magnitude / 100);
    auto positive = rules.sigmoid[slot];
    if (slot + 1 < rules.sigmoid.size())
        positive += (rules.sigmoid[slot + 1] - positive) * (magnitude % 100) / 100;
    return x < 0 ? 1000 - positive : positive;
}

CommanderFate fate(const ArmyRules& rules, bool winner, std::int32_t share, std::uint64_t digit) noexcept {
    const auto exposure = winner ? 1000 - share : share;
    const auto kill = std::clamp<std::int64_t>(
        std::int64_t{winner ? rules.battle_kill_winner_pm : rules.battle_kill_loser_pm} * exposure / 500,
        0,
        1000);
    const auto wound = std::clamp<std::int64_t>(
        std::int64_t{winner ? rules.battle_wound_winner_pm : rules.battle_wound_loser_pm} * exposure / 500,
        0,
        1000);
    if (digit < static_cast<std::uint64_t>(kill))
        return CommanderFate::Killed;
    if (digit < static_cast<std::uint64_t>(kill + wound))
        return CommanderFate::Wounded;
    return CommanderFate::Unharmed;
}

}  // namespace

std::int32_t assault_morale(const ArmyRules& rules, std::int32_t before, bool won) {
    return std::clamp(
        before + 100 * (won ? rules.battle_morale_winner : -rules.siege_failed_morale), 0, kMaxMoraleX100);
}

int assault_loss_multiplier(const ArmyRules& rules, int wall_pm) {
    return static_cast<int>(std::clamp<std::int64_t>(std::int64_t{rules.siege_assault_loss_base} +
                                                         std::clamp(wall_pm, 0, static_cast<int>(kMaxWallPm)),
                                                     0,
                                                     std::numeric_limits<int>::max()));
}

std::int64_t neutral_battle_power(const ArmyRules& rules, const Army& army, int martial, int supply_x100) {
    auto supplied = army;
    supplied.supply_x100 = supply_x100;
    BattleContext context;
    context.martial[0] = martial;
    return strength(rules, supplied, Army{}, context, 0, nullptr).power;
}

BattleReport estimate_battle(const ArmyRules& rules,
                             const Army& attacker,
                             const Army& defender,
                             const BattleContext& context,
                             economy::Breakdown* attacker_power,
                             economy::Breakdown* defender_power,
                             economy::Breakdown* probability) {
    BattleReport report;
    report.kind = context.assault ? BattleKind::Assault : BattleKind::Field;
    report.sides[0] = strength(rules, attacker, defender, context, 0, attacker_power);
    report.sides[1] = strength(rules, defender, attacker, context, 1, defender_power);
    const auto a = report.sides[0].power, b = report.sides[1].power;
    const auto sum = static_cast<std::uint64_t>(a) + static_cast<std::uint64_t>(b);
    const auto magnitude = sum == 0 ? 0 : ratio(a >= b ? a - b : b - a, sum);
    report.x = static_cast<std::int16_t>(a >= b ? magnitude : -magnitude);
    const auto raw = sigmoid(rules, report.x);
    report.p_win_pm = static_cast<std::uint16_t>(std::clamp(raw, rules.battle_p_min, rules.battle_p_max));
    if (probability != nullptr)
        probability_tree(report,
                         raw,
                         *probability,
                         context.assault ? assault_loss_multiplier(rules, context.wall_pm[1]) : 0);
    return report;
}

BattleReport resolve_battle(const ArmyRules& rules,
                            const Army& attacker,
                            const Army& defender,
                            const BattleContext& context,
                            std::uint64_t roll,
                            const std::array<ProvinceId, 2>& retreats) {
    auto report = estimate_battle(rules, attacker, defender, context);
    report.roll = static_cast<std::uint16_t>(roll % 1000);
    report.winner_side = report.roll < report.p_win_pm ? 0 : 1;
    const auto winner = report.winner_side;
    const auto loser = static_cast<std::size_t>(1 - winner);
    const auto sum =
        static_cast<std::uint64_t>(report.sides[0].power) + static_cast<std::uint64_t>(report.sides[1].power);
    const auto share = ratio(report.sides[winner].power, sum);
    for (std::size_t i = 0; i < report.sides.size(); ++i) {
        auto& side = report.sides[i];
        const bool won = i == winner;
        const auto exposure = won ? 1000 - share : share;
        const auto base = won ? rules.battle_loss_winner : rules.battle_loss_loser;
        auto fraction = std::max<std::int64_t>(0, std::int64_t{base} * exposure / 500);
        if (context.assault)
            fraction = scale(fraction, assault_loss_multiplier(rules, context.wall_pm[1]));
        fraction = std::min<std::int64_t>(fraction, std::clamp(rules.battle_max_loss, 0, 1000));
        const auto total = army_size(side.comp_before) * static_cast<std::uint64_t>(fraction) / 1000;
        side.losses = distribute_total_losses(rules, side.comp_before, total);
        side.morale_after = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            side.morale_before + (won ? std::int64_t{rules.battle_morale_winner} * 100
                                      : -std::int64_t{rules.battle_morale_loser} * share * 100 / 500),
            0,
            kMaxMoraleX100));
        if (context.assault && i == 0)
            side.morale_after = assault_morale(rules, side.morale_before, won);
        if (side.commander.valid())
            side.fate = fate(rules, won, share, won ? (roll / 1'000'000) % 1000 : (roll / 1000) % 1000);
    }
    if (context.assault)
        return report;
    auto& defeated = report.sides[loser];
    if (!retreats[loser].valid()) {
        Composition remaining{};
        for (std::size_t k = 0; k < kBranchCount; ++k)
            remaining[k] = defeated.comp_before[k] - defeated.losses[k];
        const auto extra = distribute_total_losses(
            rules,
            remaining,
            army_size(remaining) *
                static_cast<std::uint64_t>(std::clamp(rules.battle_no_retreat_extra_loss_pm, 0, 1000)) /
                1000);
        for (std::size_t k = 0; k < kBranchCount; ++k)
            defeated.losses[k] += extra[k];
        defeated.morale_after = 0;
    }
    const auto remaining = army_size(defeated.comp_before) - army_size(defeated.losses);
    const auto minimum = minimum_army_size(rules, loser == 0 ? attacker.tag : defender.tag);
    if (remaining > 0 && remaining >= minimum)
        report.retreat_to = retreats[loser];
    return report;
}

void battle_power_breakdown(const BattleSide& side, economy::Breakdown& tree) {
    power_tree(side, tree);
}

void battle_probability_breakdown(const BattleReport& report, economy::Breakdown& tree) {
    // The raw sigmoid and historical clamp limits were not saved. Keep the final
    // probability authoritative instead of applying today's table or clamp.
    probability_tree(report, report.p_win_pm, tree);
}

void battle_losses_breakdown(const BattleSide& side, economy::Breakdown& tree) {
    tree.begin(
        battle_term::kLosses, economy::Unit::People, static_cast<std::int64_t>(army_size(side.losses)));
    const auto base = tree.add_term(economy::kRootNode, battle_term::kBaseLoss, tree.total());
    for (std::size_t k = 0; k < kBranchCount; ++k)
        tree.add_term(base, static_cast<std::uint16_t>(battle_term::kInfantryLoss + k), side.losses[k]);
    PAT_ASSERT(tree.is_consistent(), "battle losses breakdown is inconsistent");
}

std::array<BattleFactor, kBattleMultCount + 2> battle_deciding_factors(const BattleReport& report) {
    const auto& winner = report.sides[std::min<std::size_t>(report.winner_side, 1)];
    const auto& loser = report.sides[1 - std::min<std::size_t>(report.winner_side, 1)];
    const auto baseline = chain(winner.base_power, winner.mult_pm);
    std::array<BattleFactor, kBattleMultCount + 2> factors{};
    factors[0] = {battle_term::kBase,
                  economy::saturating_sub(baseline, chain(loser.base_power, winner.mult_pm))};
    for (std::size_t k = 0; k < kBattleMultCount; ++k) {
        auto substituted = winner.mult_pm;
        substituted[k] = loser.mult_pm[k];
        factors[k + 1] = {static_cast<std::uint16_t>(battle_term::kQuality + k),
                          economy::saturating_sub(baseline, chain(winner.base_power, substituted))};
    }
    factors.back() = {battle_term::kSally,
                      economy::saturating_sub(
                          economy::saturating_sub(winner.power, baseline),
                          economy::saturating_sub(loser.power, chain(loser.base_power, loser.mult_pm)))};
    std::sort(factors.begin(), factors.end(), [](const BattleFactor& a, const BattleFactor& b) {
        const auto a_abs = core::detail::abs_u64(a.contribution),
                   b_abs = core::detail::abs_u64(b.contribution);
        return a_abs != b_abs ? a_abs > b_abs : a.code < b.code;
    });
    return factors;
}

}  // namespace pat::sim::army
