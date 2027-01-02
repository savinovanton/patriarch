#pragma once

#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/roads.hpp"

#include <cstdint>
#include <span>
#include <vector>

// CPU side of the river ribbons (E5-A10, #458; docs/dev/map-art-direction.md section 13). Every river
// polyline of the map (RVEC, or traced from the heights for maps without one) becomes a strip of two
// vertices per point: smoothed once (Chaikin, the ends stay), long segments split, the half width taken
// from the width class. The vertex shader lays the strip on the terrain, keeps it at least about a pixel
// wide and widens it by an antialiasing margin; see vs_river in terrain.hlsl. No graphics API here.

namespace pat::engine {

/// Must match RiverIn in terrain.hlsl (32 bytes).
struct RiverVertex {
    float x = 0.0f;  ///< Centre of the river at this point, texels.
    float y = 0.0f;
    float tx = 0.0f;  ///< Unit tangent, downstream.
    float ty = 0.0f;
    float half_width = 0.0f;  ///< Texels.
    float along = 0.0f;       ///< Distance from the source in texels, or 0..1 for each ford.
    float side = 0.0f;        ///< -1 left bank, +1 right bank.
    float seed = 0.0f;        ///< 0..1 per river, varies the patterns between rivers.
};
static_assert(sizeof(RiverVertex) == 32, "RiverVertex must match RiverIn in terrain.hlsl");

struct RiverMesh {
    struct Strip {
        std::size_t river;
        std::size_t first_vertex;
        std::size_t end_vertex;
    };

    std::vector<RiverVertex> vertices;
    std::vector<std::uint32_t> indices;  ///< Triangle list.
    std::vector<Strip> strips;           ///< River ranges, in input order.
};

/// Full width of a river in texels for its width class [предл.]: 0.3 + 0.1 per class, so a Natural Earth
/// river of scalerank 3 (Volga, class 27) is 3 texels (about 4 km on the real map: wider than life, sized
/// for the screen) and a small one (class 6) 0.9.
[[nodiscard]] float river_width_texels(std::uint8_t width_class) noexcept;

/// Segments longer than this (texels) are split, so the strip follows the terrain.
inline constexpr float kRiverMaxSegment = 2.0f;

[[nodiscard]] RiverMesh build_river_mesh(std::span<const mapdata::River> rivers);

/// Land ribbons using the same display centreline as road traffic. Corner fillets stay inside
/// checked pixels; settlements, junctions and fords stay fixed. Width and seed retain their classes:
/// seed 0 is trail, seed 1 is tract.
[[nodiscard]] RiverMesh build_road_mesh(std::span<const mapdata::RoadPolyline> roads);

/// One strip per consecutive run of annotated ford points, extended to the nearest bank on each
/// available side. Along is normalized by strip length, seed carries 0 (trail) or 1 (tract).
[[nodiscard]] RiverMesh build_road_crossing_mesh(std::span<const mapdata::RoadPolyline> roads);

}  // namespace pat::engine
