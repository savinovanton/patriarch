#include "pat/content/settlement_sites.hpp"

#include "pat/core/file_io.hpp"
#include "pat/core/json_reader.hpp"
#include "pat/core/rng.hpp"
#include "pat/mapdata/map_migrate.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace pat::content {

namespace {

using core::Error;
using core::JsonValue;

std::optional<double> number_of(const JsonValue& v) {
    if (v.type != JsonValue::Type::number) {
        return std::nullopt;
    }
    double out = 0.0;
    const char* first = v.text.data();
    const char* last = first + v.text.size();
    const auto [end, ec] = std::from_chars(first, last, out);
    if (ec != std::errc{} || end != last) {
        return std::nullopt;
    }
    return out;
}

std::optional<SeatKind> kind_of(std::string_view text) {
    if (text == "town") {
        return SeatKind::Town;
    }
    if (text == "ostrog") {
        return SeatKind::Ostrog;
    }
    if (text == "split") {
        return SeatKind::Split;
    }
    return std::nullopt;
}

std::uint32_t seed_of(std::string_view key) {
    const std::uint64_t h = core::fnv1a64(key);
    return static_cast<std::uint32_t>(h ^ (h >> 32U));
}

mapdata::SettlementRank rank_of(SeatKind kind) {
    switch (kind) {
        case SeatKind::Ostrog:
            return mapdata::SettlementRank::Ostrog;
        case SeatKind::Split:
            return mapdata::SettlementRank::Sloboda;
        case SeatKind::Town:
            break;
    }
    return mapdata::SettlementRank::Town;
}

/// A generated map: a rank by the hash of the key (one ostrog in eight, two towns, the rest slobodas).
mapdata::SettlementRank generated_rank(std::uint32_t seed) {
    switch (seed % 8U) {
        case 0:
            return mapdata::SettlementRank::Ostrog;
        case 1:
        case 2:
            return mapdata::SettlementRank::Town;
        default:
            return mapdata::SettlementRank::Sloboda;
    }
}

bool in_province(const mapdata::MapData& map, std::int64_t x, std::int64_t y, std::uint16_t id) {
    return x >= 0 && y >= 0 && x < static_cast<std::int64_t>(map.width) &&
           y < static_cast<std::int64_t>(map.height) &&
           map.provinces[map.index(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))] == id;
}

/// The point itself when it lies in the province, else the centre of the nearest pixel of the province
/// within kSeatSnapRadius (rings of growing Chebyshev distance, raster order inside a ring), else the anchor.
std::pair<float, float>
place_in(const mapdata::MapData& map, const mapdata::Province& p, double x, double y) {
    const auto px = static_cast<std::int64_t>(std::floor(x));
    const auto py = static_cast<std::int64_t>(std::floor(y));
    if (in_province(map, px, py, p.id)) {
        return {static_cast<float>(x), static_cast<float>(y)};
    }
    const auto r_max = static_cast<std::int64_t>(kSeatSnapRadius);
    for (std::int64_t r = 1; r <= r_max; ++r) {
        for (std::int64_t yy = py - r; yy <= py + r; ++yy) {
            for (std::int64_t xx = px - r; xx <= px + r; ++xx) {
                if (std::max(std::abs(xx - px), std::abs(yy - py)) != r || !in_province(map, xx, yy, p.id)) {
                    continue;
                }
                return {static_cast<float>(xx) + 0.5f, static_cast<float>(yy) + 0.5f};
            }
        }
    }
    const mapdata::PixelPoint a = mapdata::province_anchor(map, p);
    return {static_cast<float>(a.x) + 0.5f, static_cast<float>(a.y) + 0.5f};
}

}  // namespace

core::Result<std::vector<SeatPoint>, Error> parse_seat_points(std::string_view geojson) {
    using R = core::Result<std::vector<SeatPoint>, Error>;
    const auto bad = [](std::string message) {
        return R::err(Error{kBadSeats, "seats: " + std::move(message)});
    };
    auto root = core::parse_json(geojson);
    if (!root) {
        return bad(root.error().message);
    }
    const JsonValue* features = root.value().find("features");
    if (features == nullptr || !features->is_array()) {
        return bad("no features array");
    }
    std::vector<SeatPoint> out;
    for (const JsonValue& feature : features->items) {
        const JsonValue* geometry = feature.find("geometry");
        const JsonValue* type = geometry != nullptr ? geometry->find("type") : nullptr;
        if (type == nullptr || !type->is_string() || type->text != "Point") {
            continue;  // coverage polygons and the like
        }
        const JsonValue* props = feature.find("properties");
        const JsonValue* key = props != nullptr ? props->find("key") : nullptr;
        const JsonValue* kind = props != nullptr ? props->find("kind") : nullptr;
        const JsonValue* coords = geometry->find("coordinates");
        if (key == nullptr || !key->is_string() || key->text.empty()) {
            return bad("a point without a key");
        }
        const auto k = kind != nullptr && kind->is_string() ? kind_of(kind->text) : std::nullopt;
        if (!k) {
            return bad("point '" + key->text + "': kind must be town, ostrog or split");
        }
        if (coords == nullptr || !coords->is_array() || coords->items.size() < 2) {
            return bad("point '" + key->text + "': no coordinates");
        }
        const auto lon = number_of(coords->items[0]);
        const auto lat = number_of(coords->items[1]);
        if (!lon || !lat || std::abs(*lat) > 90.0 || std::abs(*lon) > 180.0) {
            return bad("point '" + key->text + "': bad coordinates");
        }
        out.push_back({key->text, *k, *lon, *lat});
    }
    return R::ok(std::move(out));
}

core::Result<std::vector<SeatPoint>, Error> read_seat_points(const std::filesystem::path& file) {
    using R = core::Result<std::vector<SeatPoint>, Error>;
    auto text = core::read_file_text(file);
    if (!text) {
        return R::err(Error{kSeatsReadFailed, "cannot read " + file.string()});
    }
    return parse_seat_points(text.value());
}

std::vector<mapdata::SettlementSite> build_settlement_sites(const mapdata::MapData& map,
                                                            const SettlementInputs& inputs) {
    std::vector<mapdata::SettlementSite> out;
    if (map.provinces.size() != map.pixel_count()) {
        return out;
    }
    std::map<std::string_view, const SeatPoint*> seats;
    for (const SeatPoint& s : inputs.seats) {
        seats.emplace(s.key, &s);
    }
    for (const mapdata::Province& p : map.province_list) {
        const std::string key =
            p.id <= inputs.keys.size() ? inputs.keys[p.id - 1U] : mapdata::generated_province_key(p.id);
        mapdata::SettlementSite site;
        site.province = p.id;
        site.seed = seed_of(key);
        if (inputs.seats.empty()) {
            const mapdata::PixelPoint a = mapdata::province_anchor(map, p);
            site.x = static_cast<float>(a.x) + 0.5f;
            site.y = static_cast<float>(a.y) + 0.5f;
            site.rank = generated_rank(site.seed);
        } else {
            const auto it = seats.find(key);
            if (it == seats.end()) {
                continue;  // land without a seat: neighbours, unsettled pieces
            }
            const SeatPoint& seat = *it->second;
            if (inputs.projection != nullptr) {
                const mapdata::RasterPoint r = inputs.projection->lonlat_raster({seat.lon_deg, seat.lat_deg});
                std::tie(site.x, site.y) = place_in(map, p, r.x, r.y);
            } else {
                const mapdata::PixelPoint a = mapdata::province_anchor(map, p);
                site.x = static_cast<float>(a.x) + 0.5f;
                site.y = static_cast<float>(a.y) + 0.5f;
            }
            site.rank = rank_of(seat.kind);
        }
        if (!inputs.capital.empty() && key == inputs.capital) {
            site.rank = mapdata::SettlementRank::Capital;
        }
        out.push_back(site);
    }
    return out;
}

}  // namespace pat::content
