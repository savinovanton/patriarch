#pragma once

#include "pat/engine/settlements.hpp"

#include <cstdint>
#include <span>
#include <vector>

namespace pat::engine {

inline constexpr std::uint32_t kGroundTile = 16;
inline constexpr std::uint32_t kGroundSamples = 4;
inline constexpr std::uint32_t kGroundPage = kGroundTile * kGroundSamples + 2;
inline constexpr std::uint32_t kGroundMaxPages = 4096;

struct SettlementGround {
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    std::vector<std::uint32_t> pages;  ///< Row major: 0 = empty, otherwise atlas page index + 1.
    std::uint32_t atlas_width = 0;
    std::uint32_t atlas_height = 0;
    std::vector<std::uint32_t> texels;  ///< RGBA8: yard, footpath, paving, meadow transition.
};

/// Sparse, deterministic visual masks; does not change placement. Samples lie at (i + 0.5) / 4.
/// Page gutters copy neighboring samples, including diagonal neighbors. Markers and fields are ignored.
/// At most 4096 occupied pages and 65536 input sites are processed. Oversized index tables (>4M entries)
/// return an empty result. River/water exclusion remains the responsibility of the terrain renderer.
[[nodiscard]] SettlementGround
build_settlement_ground(std::span<const BuildingSite> sites, std::uint32_t width, std::uint32_t height);

}  // namespace pat::engine
