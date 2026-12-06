#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/physical_layer.hpp"
#include "pat/mapdata/pmd2_container.hpp"
#include "pat/mapdata/rivers.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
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
// The corrections container (Geo-16, ADR-0007 section 6): the same set packed into a PMD2 file of
// kind 3 (`mapgen --pack-fixes physical_fixes.json corrections.pmd`), which --physical-fixes accepts
// in place of the JSON. Chunks:
//   CFIX (critical, blob, version 1)  the fixes in order of application with their metadata:
//        str projection_id | str date | u16 ref_count { str key; str text } |
//        u16 fix_count { str id | u8 kind | u8 confidence | str name | i32 year | str note |
//                        u16 n { str manifest source id } | u16 n { str reference key } |
//                        drain: u8 code, i32 lower_m | flood: i32 level_m, u32 x, u32 y |
//                        drop_river: u16 n { str river key } }
//   CMSK (critical, tiled u8 raster, version 1)  the drain codes (0 = untouched), full resolution.
//   PROV (optional)  provenance of the set: the manifest sources and files it was built from.
// Strings are u16 length + UTF-8 (layer_codec.hpp); bind_key is 0.
//
// Offline tooling like map_import: the result is the same bit for bit for the same input.

namespace pat::mapdata {

struct Stage1Data;

namespace import_error {
inline constexpr int kBadFixes = 199;  ///< physical_fixes.json or its raster is malformed or does not fit.
}  // namespace import_error

/// 2 (Geo-22): drained pixels may be land of stage 1 (HydroLAKES reservoirs missing from Natural Earth).
/// 3 (Geo-16): the metadata of every fix (name, year, confidence, manifest sources, references, note),
/// the references and the provenance of the set. Version 2 is still read (no metadata, no provenance).
inline constexpr int kPhysicalFixesFormatVersion = 3;
inline constexpr int kPhysicalFixesOldestFormatVersion = 2;
/// Version mixed into physical_fix_hash: the hash covers what changes the map (parameters and pixels),
/// not the metadata, so it stayed the same from format 2 on.
inline constexpr int kPhysicalFixHashVersion = 2;
inline constexpr Pmd2ChunkId kFixesChunk = pmd2_chunk_id('C', 'F', 'I', 'X');
inline constexpr Pmd2ChunkId kFixMaskChunk = pmd2_chunk_id('C', 'M', 'S', 'K');
inline constexpr const char* kPhysicalFixesStepId = "history:physical-v1";
/// Width of the slope from the former shore to the valley floor of a drained reservoir [предл.].
inline constexpr std::int32_t kDrainRampPx = 3;

enum class PhysicalFixKind : std::uint8_t { drain = 1, flood = 2, drop_river = 3 };
/// Confidence of a fix, as of the zones of Geo-7 (docs/dev/history-1703.md); unknown = format 2.
enum class FixConfidence : std::uint8_t { unknown = 0, documented = 1, reconstructed = 2, approximate = 3 };

[[nodiscard]] const char* fix_kind_name(PhysicalFixKind kind) noexcept;
[[nodiscard]] const char* fix_confidence_name(FixConfidence confidence) noexcept;

/// A reference of the recipe (a publication or a data set): key and full citation.
struct FixReference {
    std::string key;   ///< [a-z0-9-], 1..64 characters.
    std::string text;  ///< valid_provenance_text.
    [[nodiscard]] bool operator==(const FixReference&) const = default;
};

struct PhysicalFix {
    std::string id;  ///< [a-z0-9-], 1..32 characters, unique.
    PhysicalFixKind kind = PhysicalFixKind::drain;
    std::uint8_t code = 0;     ///< drain: value of its pixels in the raster (1..255, unique).
    std::int32_t lower_m = 0;  ///< drain: lowering of the valley floor, 0..500 m.
    std::int32_t level_m = 0;  ///< flood: water level of 1703, -450..9000 m.
    std::uint32_t x = 0;       ///< flood: a pixel of the water body.
    std::uint32_t y = 0;
    std::vector<std::string> river_keys;  ///< drop_river: PGL1 keys, [a-z0-9-]{1,28}.
    // Metadata (format 3; empty in format 2). Not part of physical_fix_hash.
    std::string name;       ///< valid_provenance_text.
    std::int32_t year = 0;  ///< Of the dam, the canal or the state described.
    FixConfidence confidence = FixConfidence::unknown;
    std::vector<std::string> sources;  ///< Ids of the data-source manifest the fix is built from.
    std::vector<std::string> refs;     ///< Keys of PhysicalFixSet::references (the justification).
    std::string note;                  ///< The justification in words (valid_provenance_text).
    [[nodiscard]] bool operator==(const PhysicalFix&) const = default;
};

struct PhysicalFixSet {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string projection_id;
    std::string
        raster_file;   ///< raster.path (a plain name next to physical_fixes.json); empty from a container.
    std::string date;  ///< The date the geography is restored to ("1703-01-01"); format 3.
    std::vector<FixReference> references;
    std::vector<PhysicalFix> fixes;  ///< In order of application.
    std::vector<std::uint8_t> code;  ///< width x height drain codes, 0 = untouched (filled by read).
    /// Sources (manifest ids, versions, files with SHA-256) the set was built from; format 3.
    std::optional<Provenance> provenance;
    [[nodiscard]] bool operator==(const PhysicalFixSet&) const = default;
};

/// Parses physical_fixes.json (fields only: `code` is left empty).
[[nodiscard]] core::Result<PhysicalFixSet, core::Error> parse_physical_fixes(std::string_view json);

/// Reads a corrections container (kind 3) or physical_fixes.json and the u8 raster it names (same
/// directory); which one is decided by the first bytes of the file.
[[nodiscard]] core::Result<PhysicalFixSet, core::Error>
read_physical_fixes(const std::filesystem::path& file);

/// Every rule of a set, whatever it was read from: sizes, ids, kinds and their parameters, metadata
/// strings, references, drain codes unique and every code of the raster listed (when `code` is filled),
/// floods on the canvas, provenance (validate_provenance). Errors: import_error::kBadFixes.
[[nodiscard]] core::Result<void, core::Error> validate_physical_fixes(const PhysicalFixSet& set);

/// The set as a PMD2 container of kind 3 (validated first; `code` must be filled).
[[nodiscard]] core::Result<std::vector<std::uint8_t>, core::Error>
serialize_physical_fixes(const PhysicalFixSet& set, const Pmd2WriterOptions& options = {});

/// Reads a corrections container: container errors 100..118, the set's rules kBadFixes. `verify_raw`
/// decodes every chunk and checks its raw_hash (tools and CI).
[[nodiscard]] core::Result<PhysicalFixSet, core::Error>
read_physical_fixes_container(std::span<const std::uint8_t> bytes, bool verify_raw = true);

/// Stable hash of one correction: its parameters and, for drain, the pixels of its code.
[[nodiscard]] std::uint64_t physical_fix_hash(const PhysicalFixSet& set, const PhysicalFix& fix);

/// physical_fix_hash of every fix in file order (one pass over the raster, not one per fix).
[[nodiscard]] std::vector<std::uint64_t> physical_fix_hashes(const PhysicalFixSet& set);

struct PhysicalFixReport {
    std::vector<std::size_t> changed_px;  ///< Per fix in file order: pixels drained or flooded.
    std::size_t dropped_lines = 0;        ///< By drop_physical_fix_rivers.
};

/// Applies the drain and flood corrections to the rasters of `data` in file order and appends the
/// step kPhysicalFixesStepId and one PROV correction per fix (id + physical_fix_hash) to
/// `data.provenance`; the sources of the set's provenance join those of `data` (files of a source
/// already listed are added by path). Errors: a set of another size or projection, a flood that does
/// not start on water.
[[nodiscard]] core::Result<PhysicalFixReport, core::Error> apply_physical_fixes(const PhysicalFixSet& set,
                                                                                Stage1Data& data);

/// Removes the polylines whose key a drop_river correction lists; returns how many went.
std::size_t drop_physical_fix_rivers(const PhysicalFixSet& set, PglFile& rivers);

}  // namespace pat::mapdata
