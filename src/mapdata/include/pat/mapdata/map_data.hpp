#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Map data shared by the offline generator (tools/mapgen) and the game (ADR-0003, E3-T03).
//
// The map is a set of equally sized raster layers (row-major, top row first, one entry per pixel):
//   heights    u16  elevation; the waterline is exactly `sea_level` (land iff height > sea_level)
//                   unless the map has a water mask
//   provinces  u16  0 = water / no province, 1..N = province id
//   materials  u8   surface material (Material enum), used to texture the terrain
//   water_body u16  optional water mask of PMD2 maps (see MapData::water_body); when it is present it,
//                   not the heights, says where water is
// plus a table with one record per province (colour, centroid, area, neighbours with border lengths).
// Normals are derived data: see compute_normals() in normals.hpp.

namespace pat::mapdata {

/// Surface materials (index into the terrain material texture array).
enum class Material : std::uint8_t {
    DeepWater = 0,
    ShallowWater,
    Beach,
    Plains,
    Steppe,
    Forest,
    Hills,
    Rock,
    Snow,
    Tundra,
    Count
};

inline constexpr std::size_t kMaterialCount = static_cast<std::size_t>(Material::Count);

/// Vegetation types of the density layer (E5-A7, ADR-0007 section 3.7). The order is the order of the
/// arrays in VegetationLayer and of the planes of the stage-1 file vegetation.u8.
enum class Vegetation : std::uint8_t {
    Conifer = 0,  ///< Coniferous forest (pine, spruce, fir, larch).
    Birch,        ///< Birch and other deciduous forest.
    Farmland,     ///< Arable land.
    Bog,          ///< Bog, fen, flooded vegetation.
    Count
};

inline constexpr std::size_t kVegetationCount = static_cast<std::size_t>(Vegetation::Count);

/// Vegetation densities: per type a u8 raster, 0 = none, 255 = the whole cell. A cell is
/// 2^shift x 2^shift pixels of the base grid; the rasters are ceil(width / 2^shift) x
/// ceil(height / 2^shift). The densities of one cell add up to at most 255 (shares of one area).
/// Empty (all rasters empty) when the map has no vegetation layer.
struct VegetationLayer {
    std::uint8_t shift = 0;
    std::array<std::vector<std::uint8_t>, kVegetationCount> density;

    [[nodiscard]] bool empty() const noexcept { return density[0].empty(); }
    /// Density of `type` at pixel (x, y) of the base grid (nearest cell); 0 without a layer.
    [[nodiscard]] std::uint8_t
    at(Vegetation type, std::uint32_t x, std::uint32_t y, std::uint32_t grid_width) const noexcept {
        const std::vector<std::uint8_t>& d = density[static_cast<std::size_t>(type)];
        if (d.empty()) {
            return 0;
        }
        const std::uint32_t cells_x = ((grid_width - 1U) >> shift) + 1U;
        return d[static_cast<std::size_t>(y >> shift) * cells_x + (x >> shift)];
    }
    [[nodiscard]] bool operator==(const VegetationLayer&) const = default;
};

/// Shared border between two provinces.
struct Border {
    std::uint16_t neighbor = 0;   ///< Province id of the other side.
    std::uint32_t length_px = 0;  ///< Number of pixel edges the two provinces share.
    [[nodiscard]] bool operator==(const Border&) const = default;
};

struct Province {
    std::uint16_t id = 0;         ///< 1-based; equals the index in MapData::province_list plus one.
    std::uint32_t color_rgb = 0;  ///< 0xRRGGBB, unique per province, used for the political map.
    std::uint32_t area_px = 0;
    std::uint16_t centroid_x = 0;
    std::uint16_t centroid_y = 0;
    std::uint16_t min_x = 0;
    std::uint16_t min_y = 0;
    std::uint16_t max_x = 0;  ///< Inclusive bounding box.
    std::uint16_t max_y = 0;
    std::uint16_t mean_height = 0;
    bool coastal = false;           ///< Touches water.
    std::vector<Border> neighbors;  ///< Sorted by neighbor id.
    [[nodiscard]] bool operator==(const Province&) const = default;
};

/// One water body of a map with a water mask (the part of a PMD2 WTBL record that drawing needs).
struct WaterSurface {
    /// The surface is the body's own level (lake, inland sea) rather than sea_level (sea).
    bool own_level = false;
    std::uint16_t level = 0;  ///< Water surface in height units (sea_level for a sea).
    [[nodiscard]] bool operator==(const WaterSurface&) const = default;
};

struct MapData {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint16_t sea_level = 0;
    /// Vertical scale: metres of elevation per height unit, times 1000 (integer, so files are exact).
    std::uint32_t metres_per_unit_milli = 0;
    std::uint64_t seed = 0;  ///< Generator seed (informational).

    std::vector<std::uint16_t> heights;
    std::vector<std::uint16_t> provinces;
    std::vector<std::uint8_t> materials;
    std::vector<Province> province_list;

    /// Water mask of a PMD2 map (WBOD + the surfaces of WTBL, ADR-0007 section 3.2): 0 = land, k = body
    /// water_surfaces[k - 1]. Empty when the water is exactly "height <= sea_level" with every body at
    /// sea_level (procedural maps, PMD1, maps migrated from PMD1); then the heights define the water.
    /// Real maps need it: land below sea level (the Caspian lowland) and lakes above it (#801).
    std::vector<std::uint16_t> water_body;
    std::vector<WaterSurface> water_surfaces;

    /// Vegetation densities of a PMD2 map with the optional VCON/VBIR/VFRM/VBOG chunks (E5-A7); empty
    /// for PMD1 and for PMD2 files without them.
    VegetationLayer vegetation;

    [[nodiscard]] std::size_t pixel_count() const noexcept {
        return static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    }
    [[nodiscard]] std::size_t index(std::uint32_t x, std::uint32_t y) const noexcept {
        return static_cast<std::size_t>(y) * width + x;
    }
    [[nodiscard]] bool has_water_mask() const noexcept { return !water_body.empty(); }
    [[nodiscard]] bool is_land(std::size_t pixel) const noexcept {
        return water_body.empty() ? heights[pixel] > sea_level : water_body[pixel] == 0;
    }
    /// Height of the visible surface: the mirror of a lake or inland sea above its bed, otherwise the
    /// height itself (a sea bed stays as it is; drawing clamps it to the waterline).
    [[nodiscard]] std::uint16_t surface_height(std::size_t pixel) const noexcept {
        const std::uint16_t h = heights[pixel];
        if (water_body.empty() || water_body[pixel] == 0) {
            return h;
        }
        const WaterSurface& w = water_surfaces[static_cast<std::size_t>(water_body[pixel]) - 1];
        return (w.own_level && w.level > h) ? w.level : h;
    }
    [[nodiscard]] const Province* province(std::uint16_t id) const noexcept {
        return (id == 0 || id > province_list.size()) ? nullptr
                                                      : &province_list[static_cast<std::size_t>(id) - 1];
    }
    /// Elevation above the waterline in metres (negative under water).
    [[nodiscard]] double elevation_m(std::uint16_t height_value) const noexcept {
        return (static_cast<double>(height_value) - static_cast<double>(sea_level)) *
               static_cast<double>(metres_per_unit_milli) / 1000.0;
    }
    [[nodiscard]] bool operator==(const MapData&) const = default;
};

}  // namespace pat::mapdata
