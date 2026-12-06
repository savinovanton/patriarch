#pragma once

#include "pat/core/result.hpp"
#include "pat/mapdata/geo_projection.hpp"
#include "pat/mapdata/map_data.hpp"
#include "pat/mapdata/map_places.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Settlements of the map (E5-A11, docs/dev/map-art-direction.md section 17): where the towns, ostrogs and
// slobodas of the provinces stand and what rank they have. The seats of the start date
// (data/history/<year>/seats.geojson, Geo-19..21: a point per province key with `kind` town | ostrog |
// split) are projected onto the map through its georeference; the rank comes from the kind and the
// capital. A map without seats (a generated one) gets a settlement in every province at its anchor pixel
// with a rank from the hash of its key.
//
// Presentation only: nothing here reaches the simulation.

namespace pat::content {

inline constexpr int kBadSeats = 4;         ///< seats.geojson is not a valid seat table.
inline constexpr int kSeatsReadFailed = 5;  ///< seats.geojson cannot be read.

enum class SeatKind : std::uint8_t {
    Town = 0,  ///< Uezd or regimental town.
    Ostrog,    ///< Fort (Siberia, the far north).
    Split,     ///< Split point of a large uezd: a posad, sloboda, village or pogost (#814 A).
};

struct SeatPoint {
    std::string key;  ///< Province key.
    SeatKind kind = SeatKind::Town;
    double lon_deg = 0.0;  ///< WGS84.
    double lat_deg = 0.0;
};

/// Parses the Point features of a seat table (FeatureCollection; other geometries - coverage polygons -
/// are skipped). Every point needs `key`, a known `kind` and two coordinates.
[[nodiscard]] core::Result<std::vector<SeatPoint>, core::Error> parse_seat_points(std::string_view geojson);
[[nodiscard]] core::Result<std::vector<SeatPoint>, core::Error>
read_seat_points(const std::filesystem::path& file);

struct SettlementInputs {
    /// Province keys in id order (`keys[i]` is province i + 1, as in PTBL); empty for a map without keys
    /// (the generated keys `p0001`, ... are used then).
    std::span<const std::string> keys;
    /// Seats of the start date; empty for a map without them (every province gets a settlement).
    std::span<const SeatPoint> seats;
    /// Projection of the map's georeference; null places the seats at the anchors of their provinces.
    const mapdata::GeoProjection* projection = nullptr;
    /// Province key of the capital (rank Capital).
    std::string_view capital;
};

/// Seats farther than this from their province (pixels, Chebyshev) are put on its anchor pixel.
inline constexpr std::uint32_t kSeatSnapRadius = 24;

/// One settlement per province with a seat (see the top of the file), in province id order. A seat that
/// falls outside its province (rounding, a coast) moves to the nearest pixel of the province.
[[nodiscard]] std::vector<mapdata::SettlementSite> build_settlement_sites(const mapdata::MapData& map,
                                                                          const SettlementInputs& inputs);

}  // namespace pat::content
