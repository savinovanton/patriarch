#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/physical_fixes.hpp"
#include "pat/mapdata/physical_layer.hpp"

#include <filesystem>
#include <string>

// The provenance of a map file as JSON (`mapgen --info FILE --provenance-json OUT`, Geo-16): what
// tools/geo/provenance.py checks against the data-source manifest and the recipe of corrections,
// without a network. Format "patriarch-map-provenance", version 1:
//
//   { "format": ..., "format_version": 1,
//     "container": "PMD1" | "PMD2", "kind": "physical" | "provinces" | "corrections" | null,
//     "width": N, "height": N, "content_id": "0x<16 hex>" | null,
//     "provenance": null | { "provenance_version", "builder", "manifest_version",
//         "sources": [{ "id", "version", "files": [{ "path", "sha256": 64 hex | null }] }],
//         "steps": [{ "id", "params_hash": "0x.." }],
//         "corrections": [{ "id", "content_id": "0x.." }] },
//     "corrections": absent | { "projection_id", "date", "references": [{ "key", "text" }],
//         "fixes": [{ "id", "kind", "confidence", "name", "year", "sources": [..], "refs": [..],
//                     "note", "content_id": "0x.." }] } }
//
// sha256 null: the file is listed without a hash (all zeros in PROV). `corrections` only for the
// corrections container; its fixes carry physical_fix_hash, the same number a map built from them
// records in its PROV.

namespace pat::mapdata {

/// The PROV object alone.
[[nodiscard]] std::string provenance_json(const Provenance& provenance);

/// The "corrections" object of a set (no pixels).
[[nodiscard]] std::string physical_fixes_json(const PhysicalFixSet& set);

/// Opens `file` strictly (every checksum, raw hashes included) and describes its provenance. PMD1 files
/// have none. Errors: container errors 100..118, the set's rules for a corrections container.
[[nodiscard]] core::Result<std::string, core::Error> map_provenance_json(const std::filesystem::path& file);

}  // namespace pat::mapdata
