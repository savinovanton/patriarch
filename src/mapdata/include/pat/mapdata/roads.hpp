#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/map_places.hpp"

#include <cstdint>
#include <span>
#include <vector>

// Derived presentation data (E36-T02). Never serialized into PMD2 or simulation state.
namespace pat::mapdata {

enum class RoadKind : std::uint8_t { Trail, Tract };

struct RoadConnection {
    std::uint16_t a = 0;  ///< Province ids, a < b; independent of content graph node order.
    std::uint16_t b = 0;
    PixelPoint start;
    PixelPoint end;
    RoadKind kind = RoadKind::Trail;
    [[nodiscard]] bool operator==(const RoadConnection&) const = default;
};

struct RoadPolyline {
    RoadConnection connection;
    /// Pixel centres: draw (x + .5, y + .5). Consecutive points are adjacent pixels, so no renderer
    /// smoothing may shortcut the checked terrain. Includes both endpoints, in connection order.
    std::vector<PixelPoint> points;
    /// Indices into points on narrow river channels (potential fords, not bridges or winter roads).
    std::vector<std::uint32_t> fords;
    [[nodiscard]] bool operator==(const RoadPolyline&) const = default;
};

enum class RoadFailure : std::uint8_t { InvalidEndpoint, NoRoute, SearchLimit };
struct UnroutedRoad {
    RoadConnection connection;
    RoadFailure reason = RoadFailure::NoRoute;
    [[nodiscard]] bool operator==(const UnroutedRoad&) const = default;
};
struct RoadNetwork {
    std::vector<RoadPolyline> roads;
    std::vector<UnroutedRoad> unrouted;
    [[nodiscard]] bool operator==(const RoadNetwork&) const = default;
};

struct RoadBuildParams {
    std::uint32_t metres_per_px = 1300;    ///< M1 EQC scale; caller supplies the scale of another map.
    std::uint32_t max_grade_pm = 200;      ///< Maximum longitudinal rise/run, per mille [proposal].
    std::uint32_t grid_step = 8;           ///< Search spacing, not terrain sampling spacing.
    std::uint32_t detour_px = 96;          ///< Search box padding on each side [proposal].
    std::uint32_t max_expansions = 32768;  ///< Deterministic work bound per connection.
    std::uint8_t max_ford_class = 6;       ///< RIVR width class: only narrow land channels [proposal].
};

/// Authoritative land/channel rule for routing and content's road-bank anchors. Inputs are validated
/// map rasters and an optional full-resolution RIVR, as for build_road_network.
[[nodiscard]] bool road_pixel_passable(const MapData& map,
                                       PixelPoint point,
                                       std::uint8_t max_ford_class,
                                       std::span<const std::uint8_t> river_ranks = {});

/// A* with integer terrain costs (distance, rise, forest, bog, river), fixed neighbour/tie order.
/// Searches a bounded local grid (at most about 260 cells per axis), checking EVERY intervening pixel
/// and both sides of diagonal corners. Water-mask pixels (seas/lakes) are always forbidden, including
/// shallow water. RIVR is optional, full-resolution width classes; narrow rivers on land may be forded,
/// wide ones are forbidden. Without RIVR there are no river constraints or ford annotations.
/// A coarse grid or the work/detour bounds can leave a connection unrouted; it is reported, never
/// replaced by an unsafe straight line. Input map is a validated MapData. Does not read/write files.
[[nodiscard]] core::Result<RoadNetwork> build_road_network(const MapData& map,
                                                           std::span<const RoadConnection> connections,
                                                           const RoadBuildParams& params = {},
                                                           std::span<const std::uint8_t> river_ranks = {});

}  // namespace pat::mapdata
