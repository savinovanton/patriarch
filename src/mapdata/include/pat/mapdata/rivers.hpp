#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/map_data.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/physical_layer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Rivers for drawing (E5-A10, #458) and for the RIVR/RVEC chunks of imported maps (Geo-14 format):
//   - parse_pgl / read_pgl_file: the PGL1 polylines of geo stage 1 (docs/dev/geodata-pipeline.md 6.4);
//   - rivers_from_polylines: Natural Earth river lines -> RiverLayer (oriented downstream by the DEM,
//     cut at the sea, unique keys, width classes from scalerank, narrowing towards a free source);
//   - trace_rivers: drainage rivers of a map without river data (procedural maps): priority-flood
//     drainage tree, flow accumulation, the larger branch continues at every junction;
//   - read_map_rivers: the RVEC chunk of a map set for the renderer (no RIVR decoding).
//
// Offline tooling and presentation (like map_import): floating point is allowed, the results are the
// same for the same input. Nothing here touches sim.

namespace pat::mapdata {

namespace river_import_error {
inline constexpr int kBadPolylines = 197;  ///< A PGL1 file is malformed or does not match the grid.
}  // namespace river_import_error

inline constexpr const char* kStage1RiversName = "rivers.pgl";

/// One PGL1 line; coordinates in 1/16 pixel (kRiverSubpixel), 0..16*width inclusive.
struct PglLine {
    std::uint8_t rank = 0;         ///< Natural Earth scalerank: smaller is more significant.
    std::string key;               ///< [a-z0-9-] or "-" when the feature has no name.
    std::vector<std::int32_t> xy;  ///< x0, y0, x1, y1, ...
};

struct PglFile {
    std::string kind;  ///< "river" or "coastline".
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<PglLine> lines;
};

[[nodiscard]] core::Result<PglFile, core::Error> parse_pgl(std::string_view text);
[[nodiscard]] core::Result<PglFile, core::Error> read_pgl_file(const std::filesystem::path& path);

/// Width class of a river line from its Natural Earth scalerank [предл.]: rank 1 (Lena) 33, 3 (Volga) 27,
/// 5 (Neva) 21, 8 (Oka) 12, 10 and less significant 6. The renderer draws about 0.1 texel per class.
[[nodiscard]] std::uint8_t width_class_of_scalerank(std::uint8_t scalerank) noexcept;

struct RiverImportReport {
    std::size_t lines = 0;     ///< PGL lines read.
    std::size_t chains = 0;    ///< Lines after joining the pieces of one name that meet end to end.
    std::size_t rivers = 0;    ///< Rivers written (a chain cut by the sea gives several).
    std::size_t reversed = 0;  ///< Chains turned around because they ran uphill.
    std::size_t sources = 0;   ///< Rivers that narrow towards a free source.
    std::size_t dropped = 0;   ///< Lines or cut pieces left with fewer than two points.
    std::size_t points = 0;
    std::size_t pixels = 0;  ///< RIVR pixels.
};

/// Natural Earth river lines -> RIVR/RVEC that pass validate_rivers against `physical`. Lines are
/// oriented downstream (a line whose start lies lower than its end is reversed), cut where they enter a
/// sea or an inland sea (the cut ends at the last land position along the segment), and keyed by their
/// name ("river" when unnamed; repeats get "-2", "-3"...). A line whose start does not touch another
/// line is a source: its width class grows from a third to the full class over the first stretch.
[[nodiscard]] core::Result<RiverLayer, core::Error>
rivers_from_polylines(const PglFile& pgl, const PhysicalLayer& physical, RiverImportReport* report = nullptr);

struct RiverTraceParams {
    /// Upstream area (pixels) from which a channel counts as a river; 0 = automatic (cells / 2500, at
    /// least 48).
    std::uint32_t min_area_px = 0;
    /// Rivers shorter than this many cells are left out (stubs at the coast).
    std::uint32_t min_length_px = 8;
    /// Larger maps are traced on a grid of 2x2, 4x4... pixel cells with at most this many cells; the
    /// areas and lengths above are then in cells.
    std::uint32_t max_pixels = 1U << 21U;
};

/// Rivers of a map from its heights alone (maps without river data, e.g. procedural ones). Every land
/// pixel (or cell of a large map) drains along a priority-flood tree to the water (or the map edge); the flow
/// is accumulated, and channels with at least `min_area_px` upstream pixels become rivers. At a junction the
/// branch with the larger upstream area continues, the other ends at the junction. Points run from the source
/// to the mouth, smoothed over five pixels; width classes grow with the logarithm of the upstream area.
[[nodiscard]] std::vector<River> trace_rivers(const MapData& map, const RiverTraceParams& params = {});

/// The rivers (RVEC) of a map file for drawing: PMD1 and PMD2 sets without RVEC give none. `map_file`
/// is either file of a PMD2 set (the rivers live in physical.pmd). The RIVR raster is not decoded.
[[nodiscard]] core::Result<std::vector<River>, core::Error>
read_map_rivers(const std::filesystem::path& map_file);

}  // namespace pat::mapdata
