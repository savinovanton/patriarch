#include "pat/content/settlement_sites.hpp"

#include "pat/content/city_landmark_content.hpp"
#include "pat/core/rng.hpp"
#include "pat/mapdata/map_migrate.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>

namespace pat::content {

namespace {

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
    if (const auto nearest = mapdata::nearest_province_pixel(
            map, p.id, px, py, kSeatSnapRadius, [](mapdata::PixelPoint) { return true; })) {
        return {static_cast<float>(nearest->x) + 0.5f, static_cast<float>(nearest->y) + 0.5f};
    }
    const mapdata::PixelPoint a = mapdata::province_anchor(map, p);
    return {static_cast<float>(a.x) + 0.5f, static_cast<float>(a.y) + 0.5f};
}

}  // namespace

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

std::vector<mapdata::CityLandmark> bind_city_landmarks(std::vector<LandmarkDefinition> definitions,
                                                       const mapdata::MapData& map,
                                                       const SettlementInputs& inputs,
                                                       std::span<const mapdata::SettlementSite> settlements) {
    std::vector<mapdata::CityLandmark> out;
    if (inputs.seats.empty()) {
        return out;
    }
    for (auto& definition : definitions) {
        mapdata::CityLandmark landmark;
        if (definition.location) {
            if (inputs.projection == nullptr || map.width < 3 || map.height < 3) {
                continue;
            }
            const auto p = inputs.projection->lonlat_raster(*definition.location);
            constexpr int kSnapRadius = 3;
            if (!(p.x >= -kSnapRadius && p.y >= -kSnapRadius && p.x < map.width + kSnapRadius &&
                  p.y < map.height + kSnapRadius)) {
                continue;
            }
            const auto land = mapdata::nearest_map_pixel(map,
                                                         static_cast<std::int64_t>(std::floor(p.x)),
                                                         static_cast<std::int64_t>(std::floor(p.y)),
                                                         kSnapRadius,
                                                         [&](mapdata::PixelPoint pixel) {
                                                             return pixel.x > 0 && pixel.y > 0 &&
                                                                    pixel.x < map.width - 1 &&
                                                                    pixel.y < map.height - 1 &&
                                                                    map.is_land(map.index(pixel.x, pixel.y));
                                                         });
            if (!land) {
                continue;
            }
            landmark.standalone = true;
            landmark.site = {static_cast<float>(land->x) + 0.5f,
                             static_cast<float>(land->y) + 0.5f,
                             0,
                             mapdata::SettlementRank::Ostrog,
                             static_cast<std::uint32_t>(core::fnv1a64(definition.key))};
        } else {
            const auto site =
                std::ranges::find_if(settlements, [&](const mapdata::SettlementSite& candidate) {
                    return candidate.province > 0 && candidate.province <= inputs.keys.size() &&
                           inputs.keys[candidate.province - 1U] == definition.key;
                });
            if (site == settlements.end()) {
                continue;
            }
            landmark.site = *site;
        }
        landmark.visible_from = definition.visible_from;
        landmark.plan = std::move(definition.plan);
        out.push_back(std::move(landmark));
    }
    return out;
}

}  // namespace pat::content
