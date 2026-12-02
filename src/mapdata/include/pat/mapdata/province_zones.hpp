#pragma once

#include "pat/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Historical province zones (Geo-7, docs/dev/history-1703.md section 6): tools/geo/history.py writes
// `zones.json` and the raster it names (`zones.u16`) next to stage1.json. A zone is the finest polygon
// known for the start date (a state, an autonomous land, later a digitised uezd); a seed is the seat of
// one province inside a zone. `mapgen --import ... --zones zones.json` then grows each province from its
// seed over the land of its own zone, so a province never crosses a zone border (the state border of
// 1703), and gives every remaining piece of land (a zone without seeds, an island) a province of its own.
//
// Offline tooling like map_import: the result is the same bit for bit for the same input.

namespace pat::mapdata {

namespace import_error {
inline constexpr int kBadZones = 198;  ///< zones.json or its raster is malformed or does not fit the map.
}  // namespace import_error

inline constexpr int kZonesFormatVersion = 1;
/// Largest distance (pixels, Chebyshev) a seed is moved to reach land of its own zone.
inline constexpr std::uint32_t kZoneSeedSnapRadius = 24;

struct ZoneInfo {
    std::uint16_t id = 0;  ///< 1..N in file order; 0 in the raster is "no zone".
    std::string key;       ///< [a-z0-9-], 1..24 characters, unique.
    std::uint32_t color_rgb = 0;
};

struct ZoneSeed {
    std::string key;  ///< Province key, [a-z0-9-], 1..32 characters, unique.
    std::uint16_t zone = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

struct ZoneSet {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string projection_id;
    std::string raster_file;  ///< raster.path (a plain name next to zones.json).
    std::vector<ZoneInfo> zones;
    std::vector<ZoneSeed> seeds;
    std::vector<std::uint16_t> zone;  ///< width x height zone ids (filled by read_zones).
};

/// Parses zones.json (fields only: `zone` is left empty).
[[nodiscard]] core::Result<ZoneSet, core::Error> parse_zones_descriptor(std::string_view json);

/// Reads zones.json and the u16 little-endian raster it names (same directory).
[[nodiscard]] core::Result<ZoneSet, core::Error> read_zones(const std::filesystem::path& file);

/// Stable hash of the zones (raster, table and seeds) for the PROV step of the province layer.
[[nodiscard]] std::uint64_t zones_hash(const ZoneSet& zones);

struct ZoneProvinces {
    std::vector<std::uint16_t> province_id;  ///< width x height, 0 where `land` is 0.
    std::vector<std::string> keys;           ///< keys[id - 1]
    std::vector<std::uint32_t> colors;       ///< colors[id - 1], not yet made unique
    std::size_t seeded = 0;                  ///< Provinces grown from seeds (ids 1..seeded).
    std::size_t leftover = 0;                ///< One per piece of land no seed reached.
    std::size_t snapped = 0;                 ///< Seeds moved to the nearest land of their zone.
};

/// Splits the land (`land[i] != 0`) into provinces: every seed grows over the 4-connected land of its
/// own zone (one breadth-first search from all seeds in file order, so a tie goes to the earlier seed);
/// every 4-connected piece of land of one zone that no seed reached becomes a province keyed
/// `<zone key>-<n>` (`unclaimed-<n>` outside all zones), n = 1, 2, ... in raster order. A seed on water
/// or in another zone is moved to the nearest land pixel of its zone within kZoneSeedSnapRadius (rings
/// of growing Chebyshev distance, raster order inside a ring); farther away it is an error, as are two
/// seeds on one pixel, a duplicate key and more than 65535 provinces.
[[nodiscard]] core::Result<ZoneProvinces, core::Error> zone_provinces(const ZoneSet& zones,
                                                                      std::span<const std::uint8_t> land);

}  // namespace pat::mapdata
