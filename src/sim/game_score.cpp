#include "pat/sim/economy/loans.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::game {

namespace {
economy::Breakdown calculate_score(const World& world,
                                   const GameRules& rules,
                                   DynastyId dynasty,
                                   const SuccessionRules& succession_rules,
                                   DecisionSnapshot* snapshot) {
    economy::Breakdown out;
    out.begin(term::kScore, economy::Unit::Score, 0);
    std::array<std::int64_t, 6> values{};
    if (world.exists(dynasty)) {
        const auto row = dynasty.index();
        if (world.economy_present()) {
            const auto treasury = world.treasury(economy::AccountRef::of(dynasty));
            if (snapshot) {
                snapshot->treasury_rub = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>(treasury / economy::kKopecksPerRouble,
                                             std::numeric_limits<std::int32_t>::min(),
                                             std::numeric_limits<std::int32_t>::max()));
            }
            if (rules.wealth_rubles > 0) {
                const auto debt = economy::dynasty_debt(world, dynasty);
                const auto divisor = std::int64_t{rules.wealth_rubles} * economy::kKopecksPerRouble;
                if (const auto net = economy::checked_sub(treasury, debt)) {
                    values[0] = *net / divisor;
                } else {
                    // Overflow requires negative treasury and positive debt: both remainder terms
                    // are negative, so dividing their sum preserves truncation toward zero.
                    values[0] =
                        treasury / divisor - debt / divisor + (treasury % divisor - debt % divisor) / divisor;
                }
            }
            for (const auto province : world.provinces_of(dynasty)) {
                values[0] +=
                    std::int64_t{world.provinces().development[province.index()]} * rules.development;
            }
        }
        if (rules.honor_divisor > 0) {
            values[1] = world.dynasties().honor[row] / rules.honor_divisor;
        }
        if (rules.prestige_divisor > 0) {
            values[1] += world.dynasties().prestige[row].to_int() / rules.prestige_divisor;
        }
        const auto members = world.members_of(dynasty);
        std::size_t offices = 0;
        for (const auto member : members) {
            offices += world.court_offices_of(member).size();
        }
        values[1] += static_cast<std::int64_t>(offices) * rules.office;
        values[2] = static_cast<std::int64_t>(members.size()) * rules.living;
        if (snapshot) {
            snapshot->honor = world.dynasties().honor[row];
            snapshot->favor_x100 = static_cast<std::uint16_t>(world.court_favor_x100(dynasty));
            snapshot->prestige = world.dynasties().prestige[row].to_int();
            snapshot->members = static_cast<std::uint16_t>(
                std::min<std::size_t>(members.size(), std::numeric_limits<std::uint16_t>::max()));
            snapshot->offices = static_cast<std::uint8_t>(
                std::min<std::size_t>(offices, std::numeric_limits<std::uint8_t>::max()));
        }
        const auto head = world.dynasties().head[row];
        if (world.dynasty_mode() && world.is_alive(head) &&
            resolve_successor(world, succession_rules, dynasty, head).winner.valid()) {
            values[2] += rules.heir;
        }
        values[3] = std::int64_t{world.influence_x100(dynasty)} * rules.influence / 100;
        // E31 has no World domain yet; keep its explicit zero term for the explanation.
        if (is_player(world, dynasty)) {
            for (const auto& goal : world.game().goals) {
                const auto kind = static_cast<std::size_t>(goal.goal);
                if (goal.state != GoalState::Done || kind >= rules.bonus.size()) {
                    continue;
                }
                const auto bonus = rules.bonus[kind];
                values[5] += goal.slot == kSecondarySlot
                                 ? economy::mul_permille(bonus, rules.secondary_bonus_pm)
                                 : bonus;
            }
        }
    }
    std::int64_t subtotal = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        out.add_term(economy::kRootNode, static_cast<std::uint16_t>(term::kWealth + i), values[i]);
        subtotal += values[i];
    }
    auto adjusted = subtotal;
    std::int32_t factor = economy::kPermilleOne;
    if (is_player(world, dynasty)) {
        for (std::uint16_t i = 0; i < world.game().setup.goal_changes; ++i) {
            adjusted = economy::mul_permille(adjusted, rules.change_factor_pm);
            factor = static_cast<std::int32_t>(economy::mul_permille(factor, rules.change_factor_pm));
        }
    }
    out.add_step(economy::kRootNode, term::kChanges, subtotal, adjusted, factor);
    const auto total =
        std::clamp(adjusted, std::int64_t{0}, std::int64_t{std::numeric_limits<std::int32_t>::max()});
    if (total != adjusted) {
        out.add_step(economy::kRootNode, term::kClamp, adjusted, total);
    }
    out.set_total(total);
    return out;
}

}  // namespace

economy::Breakdown dynasty_score(const World& world,
                                 const GameRules& rules,
                                 DynastyId dynasty,
                                 const SuccessionRules& succession_rules) {
    return calculate_score(world, rules, dynasty, succession_rules, nullptr);
}

DecisionSnapshot decision_snapshot(const World& world,
                                   const GameRules& rules,
                                   DynastyId house,
                                   const SuccessionRules& succession) {
    DecisionSnapshot snapshot;
    const auto score = calculate_score(world, rules, house, succession, &snapshot);
    snapshot.score = static_cast<std::int32_t>(score.total());
    return snapshot;
}

std::vector<ScoreRow> dynasty_ranking(const World& world,
                                      const GameRules& rules,
                                      std::span<const DynastyId> dynasties,
                                      std::int16_t year,
                                      const SuccessionRules& succession_rules) {
    std::vector<DynastyId> unique(dynasties.begin(), dynasties.end());
    std::ranges::sort(unique);
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    std::vector<ScoreRow> rows;
    rows.reserve(unique.size());
    for (const auto dynasty : unique) {
        if (world.exists(dynasty)) {
            rows.push_back(
                {year,
                 dynasty,
                 static_cast<std::int32_t>(dynasty_score(world, rules, dynasty, succession_rules).total())});
        }
    }
    std::ranges::sort(rows, score_precedes);
    return rows;
}

}  // namespace pat::sim::game
