#include "pat/core/assert.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/supply.hpp"

#include <algorithm>
#include <limits>

namespace pat::sim::army {
namespace {

// Nonnegative supply quantities use the economy's exact wide intermediate and saturation.
std::int64_t scale(std::int64_t value, std::int64_t factor) noexcept {
    return economy::checked_mul_div(std::max<std::int64_t>(0, value), std::max<std::int64_t>(0, factor), 1000)
        .value_or(std::numeric_limits<std::int64_t>::max());
}

std::int32_t forecast(std::int32_t stock, std::int32_t threshold, std::int64_t drain) noexcept {
    const auto distance = std::max(0, stock - threshold);
    if (distance == 0)
        return 0;
    if (drain == 0)
        return -1;
    return static_cast<std::int32_t>(distance / drain + (distance % drain != 0 ? 1 : 0));
}

}  // namespace

std::int64_t supply_need(const ArmyRules& rules, const Composition& comp) noexcept {
    std::int64_t need = 0;
    for (std::size_t k = 0; k < kBranchCount; ++k)
        need = economy::saturating_add(need, scale(comp[k], rules.branches[k].need));
    return army_size(comp) == 0 ? 0 : std::max<std::int64_t>(1, need);
}

SupplyPool province_supply(const ArmyRules& rules,
                           const SupplySource& source,
                           Date date,
                           std::int64_t need,
                           economy::Breakdown* limit,
                           economy::Breakdown* attrition) {
    const auto peasants = scale(source.peasants, rules.supply_peasants_share_pm);
    const auto townsfolk = scale(source.townsfolk, rules.supply_townsfolk_share_pm);
    const auto cossacks = scale(source.cossacks, rules.supply_cossacks_share_pm);
    const auto base = economy::saturating_add(economy::saturating_add(peasants, townsfolk), cossacks);
    const auto terrain_index =
        std::clamp<std::size_t>(static_cast<std::size_t>(source.terrain), 1, kTerrainCount) - 1;
    const auto terrain_pm = rules.terrains[terrain_index].supply_pm;
    const auto season_pm = rules.seasons[static_cast<std::size_t>(date.month() - 1)].supply_pm;
    const auto terrain = scale(base, terrain_pm);
    const auto season = scale(terrain, season_pm);
    const auto relation = scale(season, source.relation_pm);
    const auto buildings_pm = std::max<std::int64_t>(0, 1000LL + source.building_supply_pm);

    SupplyPool pool;
    pool.limit = scale(relation, buildings_pm);
    pool.need = std::max<std::int64_t>(0, need);
    if (pool.need > 0) {
        const auto cover = economy::checked_mul_div(pool.limit, 1000, pool.need)
                               .value_or(std::numeric_limits<std::int64_t>::max());
        pool.cover_pm = static_cast<std::int32_t>(std::min<std::int64_t>(1000, cover));
    }
    pool.shortage_pm = 1000 - pool.cover_pm;
    const auto deficit_ppm = scale(pool.shortage_pm, rules.supply_attr_max_ppm);
    const auto month = date.month();
    const auto winter_pm = month == 12 || month <= 2 ? rules.supply_winter_pm : 1000;
    pool.attrition_ppm =
        static_cast<std::int32_t>(std::min<std::int64_t>(1'000'000, scale(deficit_ppm, winter_pm)));

    if (limit != nullptr) {
        using economy::kRootNode;
        limit->begin(supply_term::kLimit, economy::Unit::People, pool.limit);
        limit->add_term(kRootNode, supply_term::kPeasants, peasants, rules.supply_peasants_share_pm);
        limit->add_term(kRootNode, supply_term::kTownsfolk, townsfolk, rules.supply_townsfolk_share_pm);
        limit->add_term(kRootNode, supply_term::kCossacks, cossacks, rules.supply_cossacks_share_pm);
        limit->add_step(kRootNode, supply_term::kTerrain, base, terrain, terrain_pm);
        limit->add_step(kRootNode, supply_term::kSeason, terrain, season, season_pm);
        limit->add_step(kRootNode, supply_term::kRelation, season, relation, source.relation_pm);
        limit->add_step(kRootNode,
                        supply_term::kBuildings,
                        relation,
                        pool.limit,
                        static_cast<std::int32_t>(
                            std::min<std::int64_t>(std::numeric_limits<std::int32_t>::max(), buildings_pm)));
        PAT_ASSERT(limit->is_consistent(), "supply limit breakdown is inconsistent");
    }
    if (attrition != nullptr) {
        using economy::kRootNode;
        attrition->begin(supply_term::kAttrition, economy::Unit::Ppm, pool.attrition_ppm);
        attrition->add_term(kRootNode, supply_term::kDeficit, deficit_ppm, pool.shortage_pm);
        attrition->add_step(kRootNode, supply_term::kWinter, deficit_ppm, pool.attrition_ppm, winter_pm);
        PAT_ASSERT(attrition->is_consistent(), "supply attrition breakdown is inconsistent");
    }
    return pool;
}

SupplyStep supply_step(const ArmyRules& rules, const SupplyPool& pool, const Army& army) noexcept {
    SupplyStep step;
    const auto stock = std::clamp(army.supply_x100, 0, kMaxMoraleX100);
    const auto morale = std::clamp(army.morale_x100, 0, kMaxMoraleX100);
    const auto shortage = std::clamp(pool.shortage_pm, 0, 1000);
    const auto drain = scale(shortage, rules.supply_drain_x100);
    const auto hunger = scale(shortage, rules.supply_hunger_x100);
    const auto threshold = std::clamp(rules.supply_attrition_below_x100, 0, kMaxMoraleX100);
    step.days_to_attrition = forecast(stock, threshold, drain);
    step.days_to_morale_50 = forecast(morale, 5000, hunger);
    step.supply_x100 = static_cast<std::int32_t>(std::clamp<std::int64_t>(
        shortage == 0 ? std::int64_t{stock} + std::max(0, rules.supply_regen_x100) : stock - drain,
        0,
        kMaxMoraleX100));
    step.morale_x100 = static_cast<std::int32_t>(std::max<std::int64_t>(0, morale - hunger));
    if (step.supply_x100 < threshold) {
        const auto ppm = std::clamp(pool.attrition_ppm, 0, 1'000'000);
        const auto total =
            economy::checked_mul_div(static_cast<std::int64_t>(army_size(army.comp)), ppm, 1'000'000)
                .value_or(0);
        step.losses = distribute_losses(rules,
                                        army.comp,
                                        static_cast<std::uint32_t>(std::min<std::int64_t>(
                                            total, std::numeric_limits<std::uint32_t>::max())));
    }
    return step;
}

}  // namespace pat::sim::army
