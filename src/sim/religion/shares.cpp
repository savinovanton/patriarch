#include "pat/sim/religion/shares.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/province_graph.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <optional>
#include <vector>

#include "event_changes.hpp"

namespace pat::sim::religion {
namespace {

using Shares = std::array<std::int32_t, kMaxShareSlots>;
constexpr std::int32_t kTotalShare = 1000;
constexpr std::int32_t kMicroPerPermille = 1000;
constexpr std::uint8_t kNoDominant = 0x0F;
constexpr std::size_t kNoSlot = kMaxShareSlots;

std::size_t slot_of(const ProvinceFaithRow& row, std::uint8_t faith) {
    if (faith == kEmptyFaith)
        return kNoSlot;
    return static_cast<std::size_t>(std::ranges::find(row.faith, faith) - row.faith.begin());
}

bool known_faith(const ReligionRules& rules, std::uint8_t faith) {
    return std::ranges::find(rules.faiths, faith, &FaithDef::id) != rules.faiths.end();
}

std::size_t ensure_slot(ProvinceFaithRow& row, std::uint8_t faith, std::size_t limit) {
    const auto existing = slot_of(row, faith);
    if (existing != kNoSlot)
        return existing;
    if (faith == kEmptyFaith)
        return kNoSlot;

    auto free = static_cast<std::size_t>(std::ranges::find(row.faith, kEmptyFaith) - row.faith.begin());
    if (free >= limit) {
        // A zero share with a pending fraction is still represented. Reuse an unused slot only.
        for (auto i = std::min(free, limit); i > 0; --i) {
            if (row.share_pm[i - 1] == 0 && row.carry[i - 1] == 0) {
                free = i - 1;
                break;
            }
        }
        if (free >= limit)
            return kNoSlot;
    }

    while (free > 0 && row.faith[free - 1] > faith) {
        row.faith[free] = row.faith[free - 1];
        row.share_pm[free] = row.share_pm[free - 1];
        row.carry[free] = row.carry[free - 1];
        --free;
    }
    while (free + 1 < row.faith.size() && row.faith[free + 1] < faith) {
        row.faith[free] = row.faith[free + 1];
        row.share_pm[free] = row.share_pm[free + 1];
        row.carry[free] = row.carry[free + 1];
        ++free;
    }
    row.faith[free] = faith;
    row.share_pm[free] = 0;
    row.carry[free] = 0;
    return free;
}

std::int32_t sum(const Shares& values) {
    return std::accumulate(values.begin(), values.end(), std::int32_t{0});
}

bool precedes(const ProvinceFaithRow& row, const Shares& scores, std::size_t left, std::size_t right) {
    if (right == kNoSlot || scores[left] != scores[right])
        return right == kNoSlot || scores[left] > scores[right];
    if (row.share_pm[left] != row.share_pm[right])
        return row.share_pm[left] > row.share_pm[right];
    return row.faith[left] < row.faith[right];
}

/// Splits a nonnegative amount exactly. The largest remainder wins, then share descending and id
/// ascending. The same allocation is used for transfers and for rebalancing clipped drift.
Shares apportion(const ProvinceFaithRow& row, const Shares& weights, std::int32_t amount) {
    Shares parts{};
    if (amount == 0)
        return parts;
    const auto total = sum(weights);
    PAT_ASSERT(total > 0, "share allocation requires a recipient");
    Shares remainder{};
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto numerator = static_cast<std::int64_t>(weights[i]) * amount;
        parts[i] = static_cast<std::int32_t>(numerator / total);
        remainder[i] = static_cast<std::int32_t>(numerator % total);
    }
    for (auto left = amount - sum(parts); left > 0; --left) {
        auto best = kNoSlot;
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (remainder[i] > 0 && precedes(row, remainder, i, best))
                best = i;
        }
        PAT_ASSERT(best != kNoSlot, "share allocation remainder has no recipient");
        ++parts[best];
        remainder[best] = 0;
    }
    return parts;
}

std::size_t dominant_slot(const ProvinceFaithRow& row, const ReligionRules& rules) {
    auto dominant = kNoSlot;
    auto largest = rules.shares_dominance_pm;
    for (std::size_t i = 0; i < row.faith.size(); ++i) {
        if (row.share_pm[i] > largest) {
            dominant = i;
            largest = row.share_pm[i];
        }
    }
    return dominant;
}

std::int32_t share_band(const ProvinceFaithRow& row,
                        std::uint8_t faith,
                        std::size_t dominant,
                        const ReligionRules& rules) {
    const auto i = slot_of(row, faith);
    if (i == kNoSlot || row.share_pm[i] < rules.shares_minority_pm)
        return 0;
    return i == dominant ? 2 : 1;
}

Shares owner_pull(const ProvinceFaithRow& row, const ReligionRules& rules, std::uint8_t owner) {
    Shares weights{};
    const auto owner_slot = slot_of(row, owner);
    if (owner_slot == kNoSlot)
        return weights;
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (i != owner_slot)
            weights[i] = std::max(0, row.share_pm[i] - rules.shares_floor_pm) * kMicroPerPermille;
    }
    const auto amount = std::min(rules.shares_owner_pull_micro, sum(weights));
    auto pull = apportion(row, weights, amount);
    for (auto& value : pull)
        value = -value;
    pull[owner_slot] = amount;
    return pull;
}

Shares persecution_carry(const ProvinceFaithRow& row,
                         const std::array<bool, kMaxFaiths + 1>& persecuted,
                         std::size_t official) {
    Shares weights{};
    if (official == kNoSlot || row.carry[official] <= 0)
        return weights;
    for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i) {
        if (persecuted[row.faith[i]])
            weights[i] = std::max<std::int32_t>(0, -row.carry[i]);
    }
    // The aligned, balanced part of the remainder continues the persecution transfer. Keeping
    // this fraction out of ordinary drift lets sub-permille persecution cross the dominance line.
    const auto amount = std::min<std::int32_t>(row.carry[official], sum(weights));
    auto carry = apportion(row, weights, amount);
    for (auto& value : carry)
        value = -value;
    carry[official] = amount;
    return carry;
}

/// Cancel the excess positive or negative movement after clipping. Reducing the magnitude of an
/// already bounded movement keeps it within its bounds and guarantees a balanced transfer.
void balance_drift(const ProvinceFaithRow& row, Shares& drift) {
    const auto net = sum(drift);
    if (net == 0)
        return;
    const auto direction = net > 0 ? 1 : -1;
    Shares weights{};
    for (std::size_t i = 0; i < drift.size(); ++i)
        weights[i] = std::max(0, direction * drift[i]);
    const auto excess = apportion(row, weights, direction * net);
    for (std::size_t i = 0; i < drift.size(); ++i)
        drift[i] -= direction * excess[i];
}

void round_drift(ProvinceFaithRow& row, const Shares& drift) {
    std::int32_t remaining = 0;
    Shares fractions{};
    for (std::size_t i = 0; i < drift.size(); ++i) {
        const auto whole = drift[i] / kMicroPerPermille;
        row.share_pm[i] = static_cast<std::uint16_t>(row.share_pm[i] + whole);
        fractions[i] = drift[i] % kMicroPerPermille;
        remaining -= whole;
    }
    const auto direction = remaining > 0 ? 1 : -1;
    Shares scores{};
    for (std::size_t i = 0; i < scores.size(); ++i)
        scores[i] = direction * fractions[i];
    for (; remaining != 0; remaining -= direction) {
        auto best = kNoSlot;
        for (std::size_t i = 0; i < scores.size(); ++i) {
            if (scores[i] > 0 && precedes(row, scores, i, best))
                best = i;
        }
        PAT_ASSERT(best != kNoSlot, "balanced drift must have a matching fractional remainder");
        row.share_pm[best] = static_cast<std::uint16_t>(row.share_pm[best] + direction);
        fractions[best] -= direction * kMicroPerPermille;
        scores[best] = 0;
    }
    for (std::size_t i = 0; i < fractions.size(); ++i)
        row.carry[i] = static_cast<std::int16_t>(fractions[i]);
}

void explain_step(economy::Breakdown& breakdown,
                  std::int32_t total,
                  std::int32_t pull,
                  std::int32_t diffusion,
                  std::int32_t persecution,
                  std::int32_t floor,
                  std::int32_t dominance) {
    breakdown.begin(21100, economy::Unit::Ppm, total);
    breakdown.add_term(economy::kRootNode, 21101, pull);
    breakdown.add_term(economy::kRootNode, 21102, diffusion);
    breakdown.add_term(economy::kRootNode, 21103, persecution);
    breakdown.add_term(economy::kRootNode, 21104, floor);
    breakdown.add_term(economy::kRootNode, 21105, dominance);
    breakdown.add_term(economy::kRootNode, 21106, total - pull - diffusion - persecution - floor - dominance);
}

bool store_shares(World& world,
                  const ProvinceFaithRow& before,
                  const ProvinceFaithRow& after,
                  const ReligionRules& rules) {
    if (before == after)
        return true;
    if (!world.set_province_faith(after))
        return false;
    const auto old_dominant = dominant_slot(before, rules);
    const auto new_dominant = dominant_slot(after, rules);
    // Faith order is the journal order, including a community newly introduced or removed by an event.
    for (const auto& faith : rules.faiths) {
        const auto old_band = share_band(before, faith.id, old_dominant, rules);
        const auto new_band = share_band(after, faith.id, new_dominant, rules);
        if (old_band != new_band) {
            (void)world.append_religion_log({0,
                                             kNoDate,
                                             LogKind::ShareBand,
                                             after.province.value(),
                                             faith.id + 256 * new_band,
                                             faith.id + 256 * old_band});
        }
    }
    return true;
}

std::optional<ProvinceFaithRow> adjusted_row(const World& world,
                                             const ProvinceFaithRow& before,
                                             const ReligionRules& rules,
                                             std::uint8_t faith,
                                             std::int16_t delta_pm) {
    if (!world.religion_enabled() || !world.exists(before.province) || !known_faith(rules, faith))
        return std::nullopt;
    auto row = before;
    auto target = slot_of(row, faith);
    if (delta_pm == 0 || (delta_pm < 0 && target == kNoSlot))
        return row;
    const auto limit = static_cast<std::size_t>(rules.limits_share_slots);
    if (target == kNoSlot)
        target = ensure_slot(row, faith, limit);
    if (target == kNoSlot)
        return std::nullopt;

    const auto share = static_cast<std::int32_t>(row.share_pm[target]);
    const auto change = std::clamp<std::int32_t>(delta_pm, -share, kTotalShare - share);
    if (change == 0)
        return before;
    Shares weights{};
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (i != target)
            weights[i] = row.share_pm[i];
    }
    if (sum(weights) == 0) {
        // A single-faith province still needs a recipient for a negative event adjustment.
        auto recipient = world.religion().meta.official_faith;
        if (recipient == faith) {
            const auto other =
                std::ranges::find_if(rules.faiths, [faith](const FaithDef& def) { return def.id != faith; });
            if (other == rules.faiths.end())
                return std::nullopt;
            recipient = other->id;
        }
        const auto recipient_slot = ensure_slot(row, recipient, limit);
        if (recipient_slot == kNoSlot)
            return std::nullopt;
        target = slot_of(row, faith);
        weights[recipient_slot] = 1;
    }
    const auto direction = change > 0 ? 1 : -1;
    const auto redistribution = apportion(row, weights, change * direction);
    for (std::size_t i = 0; i < weights.size(); ++i)
        row.share_pm[i] = static_cast<std::uint16_t>(row.share_pm[i] - direction * redistribution[i]);
    row.share_pm[target] = static_cast<std::uint16_t>(share + change);
    for (std::size_t i = 0; i < weights.size(); ++i) {
        if (row.share_pm[i] == 0 || row.share_pm[i] == kTotalShare)
            row.carry[i] = 0;
    }
    row.band = faith_share_band(row, rules);
    return row;
}

void add_neighbors(const World& world,
                   const army::ProvinceGraph& graph,
                   std::span<const ProvinceId> graph_provinces,
                   army::NodeIndex node,
                   ShareStepInput& input) {
    for (const auto& neighbor : graph.neighbors(node)) {
        const auto province = graph_provinces[neighbor.node];
        if (!world.exists(province))
            continue;
        const auto row = world.province_faith(province);
        for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i)
            input.neighbor_share_sum_pm[row.faith[i]] += row.share_pm[i];
        ++input.neighbor_count;
    }
}

}  // namespace

std::uint8_t province_owner_faith(const World& world, ProvinceId province) {
    if (!world.religion_enabled() || !world.exists(province))
        return kEmptyFaith;

    if (world.economy_present()) {
        const auto kind =
            static_cast<economy::OwnerKind>(world.economy().provinces.owner_kind[province.index()]);
        if (kind == economy::OwnerKind::Crown || kind == economy::OwnerKind::Church)
            return world.religion().meta.official_faith;
    }
    const auto owner = world.provinces().owner[province.index()];
    return owner.valid() ? world.dynasty_faith(owner).faith : kEmptyFaith;
}

std::uint8_t dominant_faith(const ProvinceFaithRow& row, const ReligionRules& rules) {
    const auto slot = dominant_slot(row, rules);
    return slot == kNoSlot ? kEmptyFaith : row.faith[slot];
}

std::uint8_t faith_share_band(const ProvinceFaithRow& row, const ReligionRules& rules) {
    const auto dominant = dominant_faith(row, rules);
    auto band = dominant == kEmptyFaith ? kNoDominant : std::min(dominant, kNoDominant);
    for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i) {
        if (row.share_pm[i] < rules.shares_minority_pm)
            band = static_cast<std::uint8_t>(band | (1U << (i + 4)));
    }
    return band;
}

ProvinceFaithRow step_faith_shares(const ProvinceFaithRow& before,
                                   const ReligionRules& rules,
                                   const ShareStepInput& input,
                                   std::uint8_t explain_faith,
                                   economy::Breakdown* breakdown) {
    auto row = before;
    const auto limit = static_cast<std::size_t>(rules.limits_share_slots);
    const auto persecuting = input.policy == ChurchPolicy::Persecution && rules.shares_persecution_micro > 0;
    std::array<bool, kMaxFaiths + 1> persecuted{};
    if (persecuting) {
        for (const auto& faith : rules.faiths)
            persecuted[faith.id] = faith.status == FaithStatus::Persecuted;
    }
    if (rules.shares_owner_pull_micro > 0 && known_faith(rules, input.owner_faith) &&
        std::ranges::any_of(row.share_pm, [&rules](auto pm) { return pm > rules.shares_floor_pm; })) {
        (void)ensure_slot(row, input.owner_faith, limit);
    }
    if (persecuting && known_faith(rules, input.official_faith) &&
        std::ranges::any_of(
            row.faith, [&persecuted](auto faith) { return faith != kEmptyFaith && persecuted[faith]; })) {
        (void)ensure_slot(row, input.official_faith, limit);
    }
    if (input.neighbor_count > 0 && rules.shares_diffusion_pm > 0) {
        // Fill remaining slots in order of neighbour presence, retaining the local communities
        // and the faiths already reserved for the owner and persecution transfers.
        auto count = static_cast<std::size_t>(
            std::ranges::count_if(row.faith, [](auto faith) { return faith != kEmptyFaith; }));
        for (; count < limit; ++count) {
            auto candidate = kEmptyFaith;
            auto largest = 0;
            for (const auto& faith : rules.faiths) {
                const auto share = input.neighbor_share_sum_pm[faith.id];
                if (share > largest && slot_of(row, faith.id) == kNoSlot) {
                    candidate = faith.id;
                    largest = share;
                }
            }
            if (candidate == kEmptyFaith)
                break;
            (void)ensure_slot(row, candidate, limit);
        }
    }

    const auto pull = owner_pull(row, rules, input.owner_faith);
    const auto official = slot_of(row, input.official_faith);
    const auto dominant = dominant_slot(row, rules);
    const auto deferred = persecuting ? persecution_carry(row, persecuted, official) : Shares{};
    Shares drift{};
    Shares diffusion{};
    Shares min_drift{};
    Shares persecution{};
    Shares floor{};
    Shares dominance{};
    for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i) {
        const auto faith = row.faith[i];
        const auto pm = static_cast<std::int32_t>(row.share_pm[i]);
        if (input.neighbor_count > 0) {
            const auto difference =
                input.neighbor_share_sum_pm[faith] - static_cast<std::int64_t>(pm) * input.neighbor_count;
            diffusion[i] =
                static_cast<std::int32_t>(difference * rules.shares_diffusion_pm / input.neighbor_count);
        }
        const auto raw = pull[i] + diffusion[i] + row.carry[i] - deferred[i];
        min_drift[i] = (std::min(pm, rules.shares_floor_pm) - pm) * kMicroPerPermille;
        const auto above_floor = std::max(min_drift[i], raw);
        floor[i] = above_floor - raw;

        auto low = i == dominant ? rules.shares_dominance_pm + 1 : 0;
        auto high = i == dominant ? kTotalShare : std::max(pm, rules.shares_dominance_pm);
        if (dominant != kNoSlot && i != dominant && pm > rules.shares_dominance_pm) {
            // Custom thresholds below 500 can leave several contenders above the line. Guard
            // the ordering as well, using their original midpoint and the lower-id tiebreak.
            const auto tie_loses = row.faith[i] < row.faith[dominant] ? 1 : 0;
            high = (pm + row.share_pm[dominant] + tie_loses) / 2 - tie_loses;
        }
        if (i == dominant) {
            for (std::size_t j = 0; j < row.faith.size(); ++j) {
                if (j != i && row.share_pm[j] > rules.shares_dominance_pm) {
                    const auto tie_loses = row.faith[j] < row.faith[i] ? 1 : 0;
                    low = std::max(low, (pm + row.share_pm[j] + tie_loses) / 2);
                }
            }
        }
        drift[i] = std::clamp(above_floor,
                              std::max(min_drift[i], (low - pm) * kMicroPerPermille),
                              (high - pm) * kMicroPerPermille);
        dominance[i] = drift[i] - above_floor;
    }
    balance_drift(row, drift);

    if (persecuting && official != kNoSlot) {
        for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i) {
            if (!persecuted[row.faith[i]] || i == official)
                continue;
            const auto requested = rules.shares_persecution_micro - deferred[i];
            const auto amount = std::min(requested, drift[i] - min_drift[i]);
            persecution[i] -= rules.shares_persecution_micro;
            persecution[official] += rules.shares_persecution_micro;
            floor[i] += requested - amount;
            floor[official] -= requested - amount;
            drift[i] -= amount;
            drift[official] += amount;
        }
    }

    if (breakdown != nullptr) {
        const auto i = slot_of(row, explain_faith);
        if (i == kNoSlot)
            explain_step(*breakdown, 0, 0, 0, 0, 0, 0);
        else
            explain_step(*breakdown,
                         drift[i] - row.carry[i],
                         pull[i],
                         diffusion[i],
                         persecution[i],
                         floor[i],
                         dominance[i]);
    }
    round_drift(row, drift);
    row.band = faith_share_band(row, rules);
    return row;
}

void tick_faith_shares(World& world,
                       const ReligionRules& rules,
                       const army::ProvinceGraph* graph,
                       std::span<const ProvinceId> graph_provinces,
                       std::vector<LogEntry>* events) {
    if (!world.religion_enabled() || world.today().day() > economy::kStaggerDays)
        return;

    constexpr auto stride = static_cast<std::uint32_t>(economy::kStaggerDays);
    const auto first = static_cast<std::uint32_t>(world.today().day() - 1);
    const auto province_count = static_cast<std::uint32_t>(world.provinces().size());
    std::vector<army::NodeIndex> nodes;
    if (graph != nullptr && graph->node_count() == graph_provinces.size() && rules.shares_diffusion_pm > 0) {
        nodes.resize((province_count + stride - 1) / stride, army::kNoNode);
        for (std::size_t i = 0; i < graph_provinces.size(); ++i) {
            const auto province = graph_provinces[i];
            if (world.exists(province) && is_monthly_slot(province.value(), world.today()))
                nodes[province.index() / stride] = static_cast<army::NodeIndex>(i);
        }
    }

    const auto& state = world.religion();
    for (auto index = first; index < province_count; index += stride) {
        const ProvinceId province(index);
        const auto owner = province_owner_faith(world, province);
        const auto* stored = world.find_province_faith(province);
        if (stored == nullptr && (owner == kEmptyFaith || owner == 0 || owner == state.meta.default_faith))
            continue;

        const auto before = stored ? *stored : world.province_faith(province);
        ShareStepInput input;
        input.owner_faith = owner;
        input.official_faith = state.meta.official_faith;
        input.policy = state.church.policy;
        if (!nodes.empty() && nodes[index / stride] != army::kNoNode)
            add_neighbors(world, *graph, graph_provinces, nodes[index / stride], input);
        const auto after = step_faith_shares(before, rules, input);
        const auto cursor = world.religion().meta.log_seq;
        (void)store_shares(world, before, after, rules);
        if (events && cursor != world.religion().meta.log_seq)
            append_event_rows(*events, world, cursor);
    }
}

bool can_adjust_faith_share(const World& world,
                            const ReligionRules& rules,
                            ProvinceId province,
                            std::uint8_t faith,
                            std::int16_t delta_pm) {
    return adjusted_row(world, world.province_faith(province), rules, faith, delta_pm).has_value();
}

bool apply_faith_share_adjustment(World& world,
                                  const ReligionRules& rules,
                                  ProvinceId province,
                                  std::uint8_t faith,
                                  std::int16_t delta_pm) {
    const auto before = world.province_faith(province);
    const auto after = adjusted_row(world, before, rules, faith, delta_pm);
    return after && store_shares(world, before, *after, rules);
}

}  // namespace pat::sim::religion
