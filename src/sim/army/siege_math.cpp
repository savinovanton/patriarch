#include "pat/sim/army/siege_math.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/losses.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::army {
std::uint32_t add_siege_losses(std::uint32_t accumulated, std::uint64_t losses) noexcept {
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(std::numeric_limits<std::uint32_t>::max(),
                                                              std::uint64_t{accumulated} + losses));
}

namespace {
std::int64_t progress_for(std::int64_t power, std::int64_t defence) noexcept {
    if (defence == 0)
        return power > 0 ? kPermille : 0;
    return economy::checked_mul_div(power, 100, defence).value_or(std::numeric_limits<std::int64_t>::max());
}

std::int32_t factor_for(std::int64_t before, std::int64_t after) noexcept {
    if (after == 0)
        return 0;
    return static_cast<std::int32_t>(
        std::min<std::int64_t>(std::numeric_limits<std::int32_t>::max(),
                               economy::checked_mul_div(before, kPermille, after)
                                   .value_or(std::numeric_limits<std::int32_t>::max())));
}

std::int32_t loss_rate(std::int64_t base, const ArmyRules& rules, bool winter) noexcept {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(
        base * (winter ? rules.siege_winter_pm : kPermille) / kPermille, 0, kPermille));
}

}  // namespace

SiegeWeek siege_week(const ArmyRules& rules,
                     const Siege& siege,
                     const Fortress& fortress,
                     std::span<const Army> attackers,
                     bool winter,
                     economy::Breakdown* out) {
    SiegeWeek week{siege, fortress, false, {}};
    std::array<std::int64_t, kBranchCount> men{}, powers{};
    for (const auto& army : attackers) {
        for (std::size_t k = 0; k < kBranchCount; ++k)
            men[k] = economy::saturating_add(men[k], army.comp[k]);
    }
    std::int64_t power = 0;
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        powers[k] = economy::checked_mul_div(men[k], rules.branches[k].siege_value, kPermille)
                        .value_or(std::numeric_limits<std::int64_t>::max());
        power = economy::saturating_add(power, powers[k]);
    }
    const auto level = std::min<std::size_t>(fortress.level, kMaxFortressLevel);
    const auto base = std::max(0, rules.siege_defence[level]);
    const auto wall = std::min(fortress.wall_pm, kMaxWallPm);
    const auto walled = std::int64_t{base} * wall / kPermille;
    const auto defence = walled + std::int64_t{fortress.garrison} * rules.siege_garrison_def / kPermille;
    const auto opening = std::min(siege.progress_pm, kPermille);
    const auto gain = std::min<std::int64_t>(kPermille - opening, progress_for(power, defence));
    week.siege.progress_pm = static_cast<std::uint16_t>(opening + gain);
    const auto wall_damage = economy::checked_mul_div(powers[static_cast<std::size_t>(Branch::Artillery)],
                                                      rules.siege_wall_dmg,
                                                      kPermille)
                                 .value_or(std::numeric_limits<std::int64_t>::max());
    week.fortress.wall_pm = static_cast<std::uint16_t>(wall - std::min<std::int64_t>(wall, wall_damage));
    week.fortress.stores_days = static_cast<std::uint16_t>(std::max(0, int{fortress.stores_days} - 7));
    const auto starving = week.fortress.stores_days < rules.siege_starving_days;
    week.siege.stage = starving                                           ? SiegeStage::Starving
                       : week.fortress.wall_pm <= rules.siege_breach_wall ? SiegeStage::Breached
                                                                          : SiegeStage::Investing;

    const auto attacker_rate = loss_rate(rules.siege_besieger_loss_pm, rules, winter);
    week.attacker_losses.reserve(attackers.size());
    for (const auto& army : attackers) {
        const auto total = army.size() * static_cast<std::uint64_t>(attacker_rate) / kPermille;
        const auto losses = distribute_total_losses(rules, army.comp, total);
        week.attacker_losses.push_back(losses);
        week.siege.losses_besieger = add_siege_losses(week.siege.losses_besieger, army_size(losses));
    }
    const auto garrison_rate =
        loss_rate(std::int64_t{rules.siege_garrison_loss_pm} + (starving ? rules.siege_hunger_loss_pm : 0),
                  rules,
                  winter);
    const auto garrison_losses = static_cast<std::uint32_t>(
        std::uint64_t{fortress.garrison} * static_cast<std::uint64_t>(garrison_rate) / kPermille);
    week.fortress.garrison -= garrison_losses;
    week.siege.losses_garrison = add_siege_losses(week.siege.losses_garrison, garrison_losses);
    week.capitulated = week.siege.progress_pm >= kPermille || week.fortress.stores_days == 0;

    if (out != nullptr) {
        using economy::kRootNode;
        out->begin(siege_term::kProgress, economy::Unit::Permille, gain);
        std::int64_t nominal = 0;
        // Branch terms are progress at nominal defence 1000, followed by defence deltas.
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            const auto part = progress_for(powers[k], kPermille);
            out->add_term(kRootNode, static_cast<std::uint16_t>(siege_term::kInfantry + k), part);
            nominal = economy::saturating_add(nominal, part);
        }
        const auto level_progress = progress_for(power, base);
        const auto wall_progress = progress_for(power, walled);
        const auto defended_progress = progress_for(power, defence);
        out->add_step(kRootNode, siege_term::kDefence, nominal, level_progress, factor_for(kPermille, base));
        out->add_step(kRootNode, siege_term::kWalls, level_progress, wall_progress, factor_for(base, walled));
        out->add_step(
            kRootNode, siege_term::kGarrison, wall_progress, defended_progress, factor_for(walled, defence));
        out->add_step(kRootNode, siege_term::kProgressLimit, defended_progress, gain);
        PAT_ASSERT(out->is_consistent(), "siege progress breakdown is inconsistent");
    }
    return week;
}

}  // namespace pat::sim::army
