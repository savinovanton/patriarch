#pragma once

#include "pat/sim/religion/tables.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::sim {
class World;
namespace army {
class ProvinceGraph;
}
namespace economy {
class Breakdown;
}

namespace religion {

/// Exact ID, including values that do not fit in the compact map-band nibble.
/// Returns kEmptyFaith when no community crosses the dominance line.
[[nodiscard]] std::uint8_t dominant_faith(const ProvinceFaithRow& row, const ReligionRules& rules);

struct ShareStepInput {
    std::uint8_t owner_faith = kEmptyFaith;
    std::uint8_t official_faith = kEmptyFaith;
    ChurchPolicy policy = ChurchPolicy::Normal;
    /// Combined whole shares of the participating neighbours, indexed by FaithDef::id.
    std::array<std::int32_t, kMaxFaiths + 1> neighbor_share_sum_pm{};
    std::int32_t neighbor_count = 0;
};

/// Current faith of the owner; Crown and Church use the official faith.
[[nodiscard]] std::uint8_t province_owner_faith(const World& world, ProvinceId province);

/// Encodes the dominant faith and small community slots for ProvinceFaithRow::band.
[[nodiscard]] std::uint8_t faith_share_band(const ProvinceFaithRow& row, const ReligionRules& rules);

/// A pure monthly step for a valid row and rules. The optional explanation reports the effective
/// change (whole share plus fractional carry) of explain_faith in parts per million.
[[nodiscard]] ProvinceFaithRow step_faith_shares(const ProvinceFaithRow& row,
                                                 const ReligionRules& rules,
                                                 const ShareStepInput& input,
                                                 std::uint8_t explain_faith = kEmptyFaith,
                                                 economy::Breakdown* breakdown = nullptr);

/// Daily pass over the current monthly slot. An optional graph uses an explicit node-to-province
/// binding (invalid ids for unbound nodes). Without a matching binding, diffusion is zero.
void tick_faith_shares(World& world,
                       const ReligionRules& rules,
                       const army::ProvinceGraph* graph = nullptr,
                       std::span<const ProvinceId> graph_provinces = {},
                       std::vector<LogEntry>* events = nullptr);

[[nodiscard]] bool can_adjust_faith_share(const World& world,
                                          const ReligionRules& rules,
                                          ProvinceId province,
                                          std::uint8_t faith,
                                          std::int16_t delta_pm);

/// Applies the internal event adjustment, clamped to the available shares. Valid no-ops succeed.
[[nodiscard]] bool apply_faith_share_adjustment(
    World& world, const ReligionRules& rules, ProvinceId province, std::uint8_t faith, std::int16_t delta_pm);

}  // namespace religion
}  // namespace pat::sim
