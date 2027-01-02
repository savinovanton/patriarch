#pragma once

#include "pat/mapdata/geo_projection.hpp"
#include "pat/mapdata/map_data.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <vector>

// Places on the map that drawing and the UI share: the anchor pixel of a province (labels) and the
// settlements of the provinces (E5-A11: the towns, ostrogs and slobodas drawn as procedural models).
// Presentation data only: nothing here reaches the simulation.

namespace pat::mapdata {

/// The pixel of a province closest to its centroid (the centroid itself may lie outside a concave
/// province); the centroid when the province has no pixel there.
struct PixelPoint {
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    [[nodiscard]] bool operator==(const PixelPoint&) const = default;
};
[[nodiscard]] PixelPoint province_anchor(const MapData& map, const Province& province);

/// A safe country baseline on its largest four-connected landmass, in continuous raster coordinates.
/// middle lies on the quadratic at t=0.5; it is not a Bezier control. area is all owned land,
/// or zero when no usable baseline exists. Missing elevation/water layers do not invalidate ownership.
struct PolityLetteringPath {
    RasterPoint start{}, middle{}, end{};
    float area = 0.0f;
};
[[nodiscard]] std::vector<PolityLetteringPath>
polity_lettering(const MapData& map, std::span<const std::uint16_t> region_of, std::size_t region_count);

/// Nearest allowed pixel within a Chebyshev radius; raster order breaks ring ties. Map is validated.
template <class Accept>
[[nodiscard]] std::optional<PixelPoint>
nearest_map_pixel(const MapData& map, std::int64_t x, std::int64_t y, std::uint32_t radius, Accept accept) {
    for (std::int64_t r = 0; r <= static_cast<std::int64_t>(radius); ++r) {
        for (auto yy = std::max<std::int64_t>(0, y - r); yy <= std::min<std::int64_t>(map.height - 1, y + r);
             ++yy) {
            for (auto xx = std::max<std::int64_t>(0, x - r);
                 xx <= std::min<std::int64_t>(map.width - 1, x + r);
                 ++xx) {
                if (std::max(std::abs(xx - x), std::abs(yy - y)) != r) {
                    continue;
                }
                const PixelPoint p{static_cast<std::uint32_t>(xx), static_cast<std::uint32_t>(yy)};
                if (accept(p)) {
                    return p;
                }
            }
        }
    }
    return std::nullopt;
}

template <class Accept>
[[nodiscard]] std::optional<PixelPoint> nearest_province_pixel(const MapData& map,
                                                               std::uint16_t province,
                                                               std::int64_t x,
                                                               std::int64_t y,
                                                               std::uint32_t radius,
                                                               Accept accept) {
    return nearest_map_pixel(map, x, y, radius, [&](PixelPoint p) {
        return map.provinces[map.index(p.x, p.y)] == province && accept(p);
    });
}

/// Rank of a settlement: what it is drawn as (E5-A11, docs/dev/map-art-direction.md section 17).
enum class SettlementRank : std::uint8_t {
    Village = 0,  ///< A hamlet of a few izbas (the drawing adds them around the seats).
    Sloboda,      ///< A posad, sloboda or large village without walls: izbas, a wooden church, a mill.
    Ostrog,       ///< A wooden fort: a palisade with towers, a church inside.
    Town,         ///< A town: a wooden kremlin with a stone cathedral, the posad around it.
    Capital,      ///< The capital: a brick kremlin, cathedrals, a bell tower, a large posad.
    Count
};
inline constexpr std::size_t kSettlementRankCount = static_cast<std::size_t>(SettlementRank::Count);

/// One settlement of a province: its position and rank. `seed` varies the layout and the models
/// (a hash of the province key, so a settlement looks the same on every map build).
struct SettlementSite {
    float x = 0.0f;  ///< Raster position, texels (pixel (x, y) covers [x, x + 1) x [y, y + 1)).
    float y = 0.0f;
    std::uint16_t province = 0;
    SettlementRank rank = SettlementRank::Town;
    std::uint32_t seed = 0;
    [[nodiscard]] bool operator==(const SettlementSite&) const = default;
};

}  // namespace pat::mapdata
