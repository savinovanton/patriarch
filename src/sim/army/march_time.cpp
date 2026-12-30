#include "pat/sim/army/march_time.hpp"

#include "pat/core/assert.hpp"

#include <algorithm>

namespace pat::sim::army {

Branch limiting_branch(const ArmyRules& rules, const Composition& comp) noexcept {
    const auto size = army_size(comp);
    std::size_t selected = kBranchCount;
    std::size_t fallback = kBranchCount;
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        if (comp[k] == 0)
            continue;
        if (fallback == kBranchCount || rules.branches[k].speed_kmd < rules.branches[fallback].speed_kmd)
            fallback = k;
        if (std::uint64_t{comp[k]} * 1000 <
            static_cast<std::uint64_t>(std::max(0, rules.movement_slow_share_pm)) * size)
            continue;
        if (selected == kBranchCount || rules.branches[k].speed_kmd < rules.branches[selected].speed_kmd)
            selected = k;
    }
    if (selected == kBranchCount)
        selected = fallback == kBranchCount ? 0 : fallback;
    return static_cast<Branch>(selected);
}

EdgeTime march_time(const ArmyRules& rules,
                    const Composition& comp,
                    const GraphEdge& edge,
                    Terrain destination,
                    Date departure,
                    economy::Breakdown* out) {
    const auto branch = limiting_branch(rules, comp);
    const auto speed = rules.branches[static_cast<std::size_t>(branch)].speed_kmd;
    const auto terrain_index = static_cast<std::size_t>(destination);
    PAT_ASSERT(terrain_index >= 1 && terrain_index <= kTerrainCount, "invalid march terrain");
    const auto terrain = rules.terrains[std::clamp<std::size_t>(terrain_index, 1, kTerrainCount) - 1].move_pm;
    const auto season = rules.seasons[static_cast<std::size_t>(departure.month() - 1)].move_pm;
    const auto road = edge.road == Road::Tract ? rules.movement_road_pm : 1000;
    const EdgeTime time = edge_days(edge.length_km, speed, terrain, season, road);
    if (out != nullptr) {
        using economy::kRootNode;
        const auto length = std::int64_t{std::max(0, edge.length_km)};
        const auto distance = length * 1000;
        const auto whole_days = [distance](std::int64_t v) {
            return distance / std::max<std::int64_t>(1, v);
        };
        const auto base = whole_days(time.v_base);
        const auto land = whole_days(time.v_terrain);
        const auto month = whole_days(time.v_season);
        const auto paved = whole_days(time.v_road);
        out->begin(march_term::kTotal, economy::Unit::Score, time.days);
        out->add_term(kRootNode, march_term::kLength, length);
        out->add_step(kRootNode, march_term::kSpeed, length, base, std::max(0, speed) * 1000);
        out->add_step(kRootNode, march_term::kTerrain, base, land, terrain);
        out->add_step(kRootNode, march_term::kSeason, land, month, season);
        out->add_step(kRootNode, march_term::kRoad, month, paved, road);
        out->add_step(kRootNode, march_term::kRounding, paved, time.days);
        PAT_ASSERT(out->is_consistent(), "march time breakdown is inconsistent");
    }
    return time;
}

}  // namespace pat::sim::army
