#include "pat/sim/army/upkeep_cost.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>

namespace pat::sim::army {

std::optional<economy::AccountRef> upkeep_account(const Army& army) noexcept {
    if (army.tag == ArmyTag::Levy)
        return std::nullopt;
    if (army.owner_kind == OwnerKind::Crown)
        return economy::AccountRef::crown();
    if (army.owner_kind == OwnerKind::Dynasty && army.owner.valid())
        return economy::AccountRef::of(army.owner);
    return std::nullopt;
}

namespace {

using economy::Kopecks;

struct Cost {
    std::array<Kopecks, kBranchCount> branches{};
    Kopecks quality = 0;
    Kopecks fortresses = 0;
    Kopecks total = 0;
    std::int32_t quality_pm = 0;
};

Cost army_cost(const ArmyRules& rules, const Army& army) {
    Cost cost;
    if (!upkeep_account(army))
        return cost;
    Kopecks base = 0;
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        cost.branches[k] = economy::saturating_mul(army.comp[k], std::max(0, rules.branches[k].upkeep_kop));
        base = economy::saturating_add(base, cost.branches[k]);
    }
    cost.quality_pm = static_cast<std::int32_t>(
        1000 + std::int64_t{std::max(0, rules.upkeep_quality_factor)} * std::min(army.quality, kMaxQuality));
    cost.total =
        economy::checked_mul_permille(base, cost.quality_pm).value_or(std::numeric_limits<Kopecks>::max());
    cost.quality = cost.total - base;
    return cost;
}

void explain(const Cost& cost, economy::Breakdown* breakdown, bool account) {
    if (breakdown == nullptr)
        return;
    using economy::kRootNode;
    breakdown->begin(upkeep_term::kTotal, economy::Unit::Kopecks, cost.total);
    for (std::size_t k = 0; k < kBranchCount; ++k)
        breakdown->add_term(
            kRootNode, static_cast<std::uint16_t>(upkeep_term::kInfantry + k), cost.branches[k]);
    breakdown->add_term(kRootNode, upkeep_term::kQuality, cost.quality, cost.quality_pm);
    if (account)
        breakdown->add_term(kRootNode, upkeep_term::kFortresses, cost.fortresses);
    PAT_ASSERT(breakdown->is_consistent(), "army upkeep breakdown is inconsistent");
}

}  // namespace

economy::Kopecks army_upkeep(const ArmyRules& rules, const Army& army, economy::Breakdown* breakdown) {
    const auto cost = army_cost(rules, army);
    explain(cost, breakdown, false);
    return cost.total;
}

economy::Kopecks account_upkeep(const World& world,
                                const ArmyRules& rules,
                                economy::AccountRef account,
                                economy::Breakdown* breakdown) {
    Cost cost;
    if (world.army_enabled() && world.economy_present() && world.resolve_account(account)) {
        // State keeps these rows ordered by army id and fortress province respectively.
        for (const auto& army : world.army().armies) {
            if (upkeep_account(army) != account)
                continue;
            const auto part = army_cost(rules, army);
            if (breakdown) {
                for (std::size_t k = 0; k < kBranchCount; ++k)
                    cost.branches[k] = economy::saturating_add(cost.branches[k], part.branches[k]);
                cost.quality = economy::saturating_add(cost.quality, part.quality);
            }
            cost.total = economy::saturating_add(cost.total, part.total);
        }
        for (const auto& fort : world.army().fortresses) {
            if (fort.holder != FortHolder::Owner ||
                economy::income_recipient(world, fort.province) != account)
                continue;
            const auto level = std::min<std::size_t>(fort.level, rules.fortress_upkeep.size() - 1);
            cost.fortresses =
                economy::saturating_add(cost.fortresses, std::max(0, rules.fortress_upkeep[level]));
        }
        cost.total = economy::saturating_add(cost.total, cost.fortresses);
    }
    explain(cost, breakdown, true);
    return cost.total;
}

}  // namespace pat::sim::army
