#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/physical_layer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Forward and inverse map projections of GEOR (ADR-0007 section 3.3) on the WGS84 ellipsoid, without
// PROJ: Albers equal-area conic, Lambert conformal conic (one or two standard parallels), Lambert
// azimuthal equal-area and the equidistant cylindrical projection. Formulas follow Snyder, "Map
// Projections - A Working Manual" (USGS PP 1395, 1987); results match PROJ to well below a metre.
//
// Floating point is fine here: this is for tools and the UI (latitude/longitude under the cursor,
// material classification in `mapgen import`), never for the simulation.

namespace pat::mapdata {

struct LonLat {
    double lon_deg = 0.0;  ///< Normalised to [-180, 180).
    double lat_deg = 0.0;
};

struct PlanePoint {
    double x_m = 0.0;  ///< Projection plane, metres, false easting/northing included.
    double y_m = 0.0;
};

/// Continuous raster coordinates: pixel (x, y) covers [x, x + 1) x [y, y + 1), its centre is
/// (x + 0.5, y + 0.5); y grows downwards (row 0 is the northern edge of the canvas). What the UI
/// gets from a cursor position on the map and what it needs to place a label or a marker.
struct RasterPoint {
    double x = 0.0;
    double y = 0.0;
};

/// Local scale factors of the projection (Snyder section 4): ratio of a short map distance to the
/// true distance on the ellipsoid. 1 means true to scale.
struct ScaleFactors {
    double meridian = 1.0;  ///< h: along the meridian (north-south).
    double parallel = 1.0;  ///< k: along the parallel (east-west).
    double areal = 1.0;     ///< Map area / true area (h k sin of the graticule angle).
};

class GeoProjection {
public:
    /// Fails (physical_error::kBadGeoref) for projection "none" and degenerate parameters
    /// (for example conic standard parallels that cancel out).
    [[nodiscard]] static core::Result<GeoProjection, core::Error> create(const GeoRef& georef);

    [[nodiscard]] PlanePoint forward(LonLat point) const noexcept;
    [[nodiscard]] LonLat inverse(PlanePoint point) const noexcept;

    /// Raster <-> plane through the GEOR origin and pixel size (exact affine map, no rounding).
    [[nodiscard]] PlanePoint raster_to_plane(RasterPoint point) const noexcept;
    [[nodiscard]] RasterPoint plane_to_raster(PlanePoint point) const noexcept;
    /// Longitude and latitude under a raster position (for example the cursor), and back (labels,
    /// markers). The canvas is continuous across 180 degrees: Chukotka east of the antimeridian
    /// (western longitudes) lies to the right of 179.9 E, not at the left edge.
    [[nodiscard]] LonLat raster_lonlat(RasterPoint point) const noexcept {
        return inverse(raster_to_plane(point));
    }
    [[nodiscard]] RasterPoint lonlat_raster(LonLat point) const noexcept {
        return plane_to_raster(forward(point));
    }
    /// Scale factors at a point, from central differences of the forward projection (the way
    /// PROJ's proj_factors does it); within 1e-7 of PROJ for the GEOR projections.
    [[nodiscard]] ScaleFactors scale_factors(LonLat point) const noexcept;

    /// Centre of pixel (x, y) of the raster described by the georeference, in the plane.
    [[nodiscard]] PlanePoint pixel_center(std::uint32_t x, std::uint32_t y) const noexcept {
        return raster_to_plane({static_cast<double>(x) + 0.5, static_cast<double>(y) + 0.5});
    }
    /// Longitude and latitude of the centre of pixel (x, y).
    [[nodiscard]] LonLat pixel_lonlat(std::uint32_t x, std::uint32_t y) const noexcept {
        return inverse(pixel_center(x, y));
    }
    /// Real area of pixel (x, y) on the WGS84 ellipsoid, square metres: a^2/2 |d(lon) x d(q)| over the
    /// pixel, q the authalic function of the latitude (Snyder 3-12), from central differences of the
    /// inverse projection across the pixel. Exact for the equal-area projections (Albers, LAEA: every
    /// pixel the same) and for a row of the cylindrical one, whose pixels are lon/lat rectangles.
    [[nodiscard]] double pixel_area_m2(std::uint32_t x, std::uint32_t y) const noexcept;
    /// True when the area of a pixel depends on its row only (the cylindrical projection).
    [[nodiscard]] bool area_depends_on_row_only() const noexcept {
        return kind_ == Projection::equirectangular;
    }
    /// Area of one pixel in the projection plane, square metres (the map area of a pixel).
    [[nodiscard]] double pixel_plane_area_m2() const noexcept { return pixel_x_ * pixel_y_; }

private:
    GeoProjection() = default;

    Projection kind_ = Projection::none;
    double lon0_ = 0.0;  // radians
    double lat0_ = 0.0;
    double x0_ = 0.0;  // false easting / northing, metres
    double y0_ = 0.0;
    double origin_x_ = 0.0;  // raster origin and pixel size, metres
    double origin_y_ = 0.0;
    double pixel_x_ = 0.0;
    double pixel_y_ = 0.0;
    // Projection constants (meaning depends on the kind; see the .cpp).
    double n_ = 0.0;
    double c_ = 0.0;
    double rho0_ = 0.0;
    double qp_ = 0.0;
    double rq_ = 0.0;
    double d_ = 0.0;
    double sin_b1_ = 0.0;
    double cos_b1_ = 0.0;
    double cos_ts_ = 1.0;
};

/// Geometry of one province on the map against the ellipsoid, for the province table.
struct ProvinceGeoStats {
    std::uint32_t pixels = 0;
    double area_km2 = 0.0;      ///< Real area on the ellipsoid (sum of pixel_area_m2).
    double map_area_km2 = 0.0;  ///< Area in the projection plane (pixels x pixel_plane_area_m2).
    LonLat centroid;            ///< Mean of its pixel centres in the plane, projected back.
    ScaleFactors scale;         ///< Distance distortion at the centroid (for travel distances).
    /// Area distortion: map area / real area (1 for the equal-area projections).
    [[nodiscard]] double area_scale() const noexcept {
        return area_km2 > 0.0 ? map_area_km2 / area_km2 : 0.0;
    }
};

/// Statistics of every province (index = province id; [0] is left empty: id 0 is "no province").
[[nodiscard]] std::vector<ProvinceGeoStats> province_geo_stats(const GeoProjection& projection,
                                                               std::uint32_t width,
                                                               std::uint32_t height,
                                                               std::span<const std::uint16_t> province_id,
                                                               std::size_t province_count);

/// Real area of every province on the ellipsoid in km^2 (index = province id, [0] = 0): the sum of
/// pixel_area_m2 over its pixels. Gameplay areas (land, population density, farmland shares) use
/// this, never pixel counts: the north-up map projection (#802) is not equal-area.
[[nodiscard]] std::vector<double> province_areas_km2(const GeoProjection& projection,
                                                     std::uint32_t width,
                                                     std::uint32_t height,
                                                     std::span<const std::uint16_t> province_id,
                                                     std::size_t province_count);

}  // namespace pat::mapdata
