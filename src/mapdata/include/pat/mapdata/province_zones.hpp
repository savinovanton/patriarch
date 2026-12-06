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
// The growth is weighted (Geo-24, docs/dev/history-1703.md section 16): a step uphill, onto a river or
// into a bog costs more than a step over flat land, so borders settle on watersheds and rivers.
//
// Offline tooling like map_import: the result is the same bit for bit for the same input.

namespace pat::mapdata {

namespace import_error {
inline constexpr int kBadZones = 198;  ///< zones.json or its raster is malformed or does not fit the map.
}  // namespace import_error

/// Version 2 adds the optional "growth" weights (Geo-24); version 1 is still read (plain growth).
inline constexpr int kZonesFormatVersion = 2;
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

/// Weights of the province growth (Geo-24): the cost of one 4-neighbour step onto a land pixel. The
/// defaults (no "growth" in zones.json) give a plain growth by distance in steps. Integers [предл.],
/// set in the recipe data/history/1703/zones.json and copied by tools/geo/history.py.
struct ZoneGrowth {
    std::uint32_t step = 1;             ///< Every step, 1..kZoneGrowthMaxWeight.
    std::uint32_t climb_per_m = 0;      ///< Per metre the step climbs (HGHT); going down is free.
    std::uint8_t relief_radius = 0;     ///< The climb is taken on HGHT box-smoothed over this radius.
    std::uint32_t river_per_class = 0;  ///< Per width class of a RIVR pixel stepped onto.
    std::uint8_t river_min_class = 0;   ///< RIVR pixels of a smaller class cost nothing extra.
    std::uint32_t bog = 0;              ///< At full bog density (vegetation.u8), pro rata below.
    [[nodiscard]] bool operator==(const ZoneGrowth&) const = default;
};

/// Largest growth weight accepted in zones.json; a path cost beyond 2^32 - 1 is an error.
inline constexpr std::uint32_t kZoneGrowthMaxWeight = 10000;
/// Largest relief_radius accepted in zones.json (pixels).
inline constexpr std::uint8_t kZoneReliefMaxRadius = 32;

struct ZoneSet {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::string projection_id;
    std::string raster_file;  ///< raster.path (a plain name next to zones.json).
    std::vector<ZoneInfo> zones;
    std::vector<ZoneSeed> seeds;
    ZoneGrowth growth;
    std::vector<std::uint16_t> zone;  ///< width x height zone ids (filled by read_zones).
};

/// The terrain the growth weighs (spans of width x height or empty: that weight then costs nothing).
struct ZoneTerrain {
    std::span<const std::uint16_t> heights;  ///< HGHT units of kImportMetresPerUnitMilli.
    std::span<const std::uint8_t> rivers;    ///< RIVR width classes, 0 = no river.
    std::span<const std::uint8_t> bog;       ///< Bog density 0..255 (the Bog plane of vegetation.u8).
};

/// Parses zones.json (fields only: `zone` is left empty).
[[nodiscard]] core::Result<ZoneSet, core::Error> parse_zones_descriptor(std::string_view json);

/// Reads zones.json and the u16 little-endian raster it names (same directory).
[[nodiscard]] core::Result<ZoneSet, core::Error> read_zones(const std::filesystem::path& file);

/// Stable hash of the zones (raster, table, seeds and growth weights) for the PROV step of the province
/// layer.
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
/// own zone, and a pixel goes to the seed with the cheapest path to it (one Dijkstra search from all
/// seeds; a step costs `zones.growth` over `terrain`; a tie goes to the seed with the smaller key, so
/// the result does not depend on the search order and every province is 4-connected); every 4-connected piece
/// of land of one zone that no seed reached becomes a province keyed
/// `<zone key>-<n>` (`unclaimed-<n>` outside all zones), n = 1, 2, ... in raster order. A seed on water
/// or in another zone is moved to the nearest land pixel of its zone within kZoneSeedSnapRadius (rings
/// of growing Chebyshev distance, raster order inside a ring); farther away it is an error, as are two
/// seeds on one pixel, a duplicate key and more than 65535 provinces.
[[nodiscard]] core::Result<ZoneProvinces, core::Error>
zone_provinces(const ZoneSet& zones, std::span<const std::uint8_t> land, const ZoneTerrain& terrain = {});

}  // namespace pat::mapdata
