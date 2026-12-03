#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/rivers.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Historical corrections of the physical geography (Geo-6, docs/dev/geodata-pipeline.md section 12):
// the modern relief and water of stage 1 turned back into the geography of 1703. tools/geo/
// physical_fixes.py turns the recipe data/history/1703/physical_fixes.json into `physical_fixes.json`
// and the raster it names (`physical_fixes.u8`, the pixels of the drained reservoirs) next to
// stage1.json; `mapgen --import ... --physical-fixes physical_fixes.json` applies them to the stage-1
// data in file order before the layers are built (ADR-0007 section 6, point 2) and records every
// applied correction in PROV (`corrections`: id + content hash) plus the step "history:physical-v1".
//
// Kinds:
//  - drain: a 20th-century reservoir. Its pixels (raster code: Natural Earth lake pixels and, for the
//    reservoirs Natural Earth lacks, HydroLAKES land pixels) become land; the height (the
//    reservoir surface in the DEM) is lowered by `lower_m` in the middle, less near the former shore
//    (linear over kDrainRampPx pixels of 4-connected distance), so a valley floor comes back. The
//    rivers of stage 1 run on through it (Natural Earth lake centre lines).
//  - flood: a sea or lake stood higher in 1703 (the Caspian, the Aral). Land 4-connected to the water
//    body at (x, y) with a known height below `level_m` joins it, as do other pixels of the same
//    water code it reaches.
//  - drop_river: canals and other artificial watercourses; the stage-1 polylines with these keys are
//    left out of the rivers.
//
// Offline tooling like map_import: the result is the same bit for bit for the same input.

namespace pat::mapdata {

struct Stage1Data;

namespace import_error {
inline constexpr int kBadFixes = 199;  ///< physical_fixes.json or its raster is malformed or does not fit.
}  // namespace import_error

/// 2 (Geo-22): drained pixels may be land of stage 1 (HydroLAKES reservoirs missing from Natural Earth).
inline constexpr int kPhysicalFixesFormatVersion = 2;
inline constexpr const char* kPhysicalFixesStepId = "history:physical-v1";
/// Width of the slope from the former shore to the valley floor of a drained reservoir [предл.].
inline constexpr std::int32_t kDrainRampPx = 3;

enum class PhysicalFixKind : std::uint8_t { drain = 1, flood = 2, drop_river = 3 };

struct PhysicalFix {
    std::string id;  ///< [a-z0-9-], 1..32 characters, unique.
    PhysicalFixKind kind = PhysicalFixKind::drain;
    std::uint8_t code = 0;     ///< drain: value of its pixels in the raster (1..255, unique).
    std::int32_t lower_m = 0;  ///< drain: lowering of the valley floor, 0..500 m.
    std::int32_t level_m = 0;  ///< flood: water level of 1703, -450..9000 m.
    std::uint32_t x = 0;       ///< flood: a pixel of the water body.
    std::uint32_t y = 0;
    std::vector<std::string> river_keys;  ///< drop_river: PGL1 keys, [a-z0-9-]{1,28}.
};

struct PhysicalFixSet {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string projection_id;
    std::string raster_file;  ///< raster.path (a plain name next to physical_fixes.json).
    std::vector<PhysicalFix> fixes;
    std::vector<std::uint8_t> code;  ///< width x height drain codes, 0 = untouched (filled by read).
};

/// Parses physical_fixes.json (fields only: `code` is left empty).
[[nodiscard]] core::Result<PhysicalFixSet, core::Error> parse_physical_fixes(std::string_view json);

/// Reads physical_fixes.json and the u8 raster it names (same directory).
[[nodiscard]] core::Result<PhysicalFixSet, core::Error>
read_physical_fixes(const std::filesystem::path& file);

/// Stable hash of one correction: its parameters and, for drain, the pixels of its code.
[[nodiscard]] std::uint64_t physical_fix_hash(const PhysicalFixSet& set, const PhysicalFix& fix);

struct PhysicalFixReport {
    std::vector<std::size_t> changed_px;  ///< Per fix in file order: pixels drained or flooded.
    std::size_t dropped_lines = 0;        ///< By drop_physical_fix_rivers.
};

/// Applies the drain and flood corrections to the rasters of `data` in file order and appends the
/// step kPhysicalFixesStepId and one PROV correction per fix to `data.provenance`. Errors: a set of
/// another size or projection, a flood that does not start on water.
[[nodiscard]] core::Result<PhysicalFixReport, core::Error> apply_physical_fixes(const PhysicalFixSet& set,
                                                                                Stage1Data& data);

/// Removes the polylines whose key a drop_river correction lists; returns how many went.
std::size_t drop_physical_fix_rivers(const PhysicalFixSet& set, PglFile& rivers);

}  // namespace pat::mapdata
