#include "pat/sim/army/losses.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/detail/wide_math.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace pat::sim::army {

Composition distribute_losses(const ArmyRules& rules, const Composition& comp, std::uint32_t total) noexcept {
    Composition losses{};
    const auto size = army_size(comp);
    if (total >= size)
        return comp;
    std::uint64_t left = total;
    std::array<std::uint64_t, kBranchCount> weights{};
    for (std::size_t k = 0; k < kBranchCount; ++k)
        weights[k] = std::uint64_t{comp[k]} * static_cast<std::uint64_t>(rules.branches[k].vuln);

    // Each repeated pass removes at least one saturated branch; the final pass rounds the
    // unsaturated quotas. Original weights remain fixed while capped branches leave the pool.
    for (std::size_t pass = 0; pass < kBranchCount && left > 0; ++pass) {
        std::uint64_t weight_sum = 0;
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            if (losses[k] < comp[k])
                weight_sum += weights[k];
        }
        std::array<std::uint64_t, kBranchCount> quotas{}, remainders{};
        std::uint64_t capped = 0;
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            if (losses[k] == comp[k])
                continue;
            // Reuse portable wide arithmetic so even full-u32 compositions cannot overflow.
            const auto numerator = core::detail::mul_u64(left, weights[k]);
            bool overflow = false;
            quotas[k] = core::detail::div_u128_by_u64(numerator, weight_sum, overflow);
            PAT_ASSERT(!overflow, "validated loss allocation quotient must fit");
            remainders[k] = core::detail::sub(numerator, core::detail::mul_u64(quotas[k], weight_sum)).lo;
            if (quotas[k] >= comp[k]) {
                losses[k] = comp[k];
                capped += comp[k];
            }
        }
        if (capped > 0) {
            left -= capped;
            continue;
        }

        for (std::size_t k = 0; k < kBranchCount; ++k) {
            if (losses[k] == comp[k])
                continue;
            losses[k] = static_cast<std::uint32_t>(quotas[k]);
            left -= quotas[k];
        }
        // The sum of fractional remainders is less than the number of active branches.
        for (std::size_t extra = 0; extra < kBranchCount && left > 0; ++extra) {
            auto best = kBranchCount;
            for (std::size_t k = 0; k < kBranchCount; ++k) {
                if (losses[k] < comp[k] && remainders[k] > 0 &&
                    (best == kBranchCount || remainders[k] > remainders[best]))
                    best = k;
            }
            PAT_ASSERT(best != kBranchCount, "loss allocation remainder must have a recipient");
            ++losses[best];
            remainders[best] = 0;
            --left;
        }
    }
    return losses;
}

Composition
distribute_total_losses(const ArmyRules& rules, const Composition& comp, std::uint64_t total) noexcept {
    Composition remaining = comp, result{};
    total = std::min(total, army_size(comp));
    // A valid army is <= 40000; splitting also keeps arbitrary full-u32 compositions bounded.
    while (total > 0) {
        const auto part = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(total, std::numeric_limits<std::uint32_t>::max()));
        const auto allocated = distribute_losses(rules, remaining, part);
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            remaining[k] -= allocated[k];
            result[k] += allocated[k];
        }
        total -= army_size(allocated);
    }
    return result;
}

}  // namespace pat::sim::army
