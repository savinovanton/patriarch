#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/ai/rules.hpp"
#include "pat/sim/entity_ids.hpp"

#include <cstdint>

namespace pat::sim {
class World;
namespace army {
class ProvinceGraph;
struct Army;
struct Owner;
}  // namespace army
using Band = std::uint8_t;
[[nodiscard]] constexpr bool owns_information(DynastyId viewer, DynastyId owner) noexcept {
    return viewer.valid() && viewer == owner;
}
[[nodiscard]] Band wealth_band(std::int64_t kopecks, const ai::AiRules& rules) noexcept;
inline constexpr int kSkillBandWidth = 5;
[[nodiscard]] Band skill_band(core::Fixed32 skill) noexcept;
inline constexpr std::int32_t kRumourVisibleX100 = 3000;
/// Only participants know which part of the total comes from the guard.
[[nodiscard]] bool plot_insider(const World& world, DynastyId viewer, std::uint32_t plot) noexcept;
[[nodiscard]] bool plot_visible(const World& world, DynastyId viewer, std::uint32_t plot) noexcept;
[[nodiscard]] bool owns_army_province(const World& world, army::Owner viewer, ProvinceId province) noexcept;
/// Owned territory is visible without a graph; adjacency requires the content graph.
[[nodiscard]] bool army_province_visible(const World& world,
                                         army::Owner viewer,
                                         ProvinceId province,
                                         const army::ProvinceGraph* graph = nullptr) noexcept;
[[nodiscard]] bool army_visible(const World& world,
                                army::Owner viewer,
                                const army::Army& army,
                                const army::ProvinceGraph* graph = nullptr) noexcept;
[[nodiscard]] bool army_visible(const World& world,
                                DynastyId viewer,
                                const army::Army& army,
                                const army::ProvinceGraph* graph = nullptr) noexcept;
}  // namespace pat::sim
