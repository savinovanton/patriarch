#include "pat/sim/economy/loans.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::game {

economy::Breakdown dynasty_score(const World& world,
                                 const GameRules& rules,
                                 DynastyId dynasty,
                                 const SuccessionRules& succession_rules) {
    economy::Breakdown out;
    out.begin(term::kScore, economy::Unit::Score, 0);
    std::array<std::int64_t, 6> values{};
    if (world.exists(dynasty)) {
        const auto row = dynasty.index();
        if (world.economy_present()) {
            if (rules.wealth_rubles > 0) {
                const auto treasury = world.treasury(economy::AccountRef::of(dynasty));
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
        for (const auto member : world.members_of(dynasty)) {
            values[1] += static_cast<std::int64_t>(world.court_offices_of(member).size()) * rules.office;
        }
        values[2] = static_cast<std::int64_t>(world.members_of(dynasty).size()) * rules.living;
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
    std::ranges::sort(rows, [](const ScoreRow& a, const ScoreRow& b) {
        return a.score != b.score ? a.score > b.score : a.dynasty < b.dynasty;
    });
    return rows;
}

}  // namespace pat::sim::game
