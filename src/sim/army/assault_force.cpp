#include "assault_force.hpp"

#include "pat/core/assert.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <numeric>

namespace pat::sim::army::assault {

Army combine(std::span<const Army> units, ArmyId lead) {
    PAT_ASSERT(units.size() <= kMaxArmies, "assault participants exceed the world army bound");
    const auto commander = std::ranges::find(units, lead, &Army::id);
    PAT_ASSERT(commander != units.end(), "assault force must contain its lead");
    Army force = *commander;
    std::array<std::uint64_t, kBranchCount> troops{};
    std::uint64_t size = 0;
    for (const auto& unit : units) {
        size += unit.size();
        for (std::size_t k = 0; k < kBranchCount; ++k)
            troops[k] += unit.comp[k];
    }
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        PAT_ASSERT(troops[k] <= std::numeric_limits<std::uint32_t>::max(),
                   "combined assault branch must fit its representation");
        force.comp[k] = static_cast<std::uint32_t>(troops[k]);
    }
    if (size != 0) {
        // Even 300 full-u32 compositions times the largest valid attribute (10000) fit in u64.
        const auto average = [&](auto member) {
            std::uint64_t weighted = 0;
            for (const auto& unit : units)
                weighted += unit.size() * static_cast<std::uint64_t>(unit.*member);
            return weighted / size;
        };
        force.quality = static_cast<std::uint8_t>(average(&Army::quality));
        force.experience = static_cast<std::uint8_t>(average(&Army::experience));
        force.morale_x100 = static_cast<std::int32_t>(average(&Army::morale_x100));
        force.supply_x100 = static_cast<std::int32_t>(average(&Army::supply_x100));
    }
    return force;
}

Army garrison(const Fortress& fortress) {
    Army defender;
    defender.owner_kind = OwnerKind::Rebels;
    defender.tag = ArmyTag::Insurgents;
    defender.pos_kind = PosKind::InProvince;
    defender.province = fortress.province;
    defender.comp[static_cast<std::size_t>(Branch::Infantry)] = fortress.garrison / 4;
    defender.comp[static_cast<std::size_t>(Branch::Irregular)] = fortress.garrison - fortress.garrison / 4;
    defender.quality = 20;
    defender.experience = 5;
    defender.morale_x100 = 7000;
    defender.supply_x100 = 10000;
    return defender;
}

std::vector<cmd::SiegeLoss> split(std::span<const Army> units, const Composition& losses) {
    std::vector<cmd::SiegeLoss> result;
    result.reserve(units.size());
    for (const auto& unit : units)
        result.push_back({unit.id, {}});
    std::vector<std::uint64_t> remainders(units.size());
    std::vector<std::size_t> order(units.size());
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        if (losses[k] == 0)
            continue;
        std::uint64_t total = 0;
        for (const auto& unit : units)
            total += unit.comp[k];
        PAT_ASSERT(losses[k] <= total, "assault branch losses cannot exceed its troops");
        std::uint64_t left = losses[k];
        for (std::size_t i = 0; i < units.size(); ++i) {
            // Both factors are u32, so the exact product fits in u64.
            const auto numerator = std::uint64_t{losses[k]} * units[i].comp[k];
            result[i].loss[k] = static_cast<std::uint32_t>(numerator / total);
            remainders[i] = numerator % total;
            left -= result[i].loss[k];
        }
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
            return remainders[a] != remainders[b] ? remainders[a] > remainders[b] : units[a].id < units[b].id;
        });
        for (std::size_t i = 0; i < left; ++i)
            ++result[order[i]].loss[k];
    }
    return result;
}

}  // namespace pat::sim::army::assault
