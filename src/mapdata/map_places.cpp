#include "pat/mapdata/map_places.hpp"

#include <cstdint>
#include <limits>

namespace pat::mapdata {

PixelPoint province_anchor(const MapData& map, const Province& p) {
    const PixelPoint centroid{p.centroid_x, p.centroid_y};
    if (p.centroid_x < map.width && p.centroid_y < map.height &&
        map.provinces[map.index(p.centroid_x, p.centroid_y)] == p.id) {
        return centroid;
    }
    std::int64_t best = std::numeric_limits<std::int64_t>::max();
    PixelPoint out = centroid;
    for (std::uint32_t y = p.min_y; y <= p.max_y && y < map.height; ++y) {
        for (std::uint32_t x = p.min_x; x <= p.max_x && x < map.width; ++x) {
            if (map.provinces[map.index(x, y)] != p.id) {
                continue;
            }
            const std::int64_t dx = static_cast<std::int64_t>(x) - p.centroid_x;
            const std::int64_t dy = static_cast<std::int64_t>(y) - p.centroid_y;
            const std::int64_t d = dx * dx + dy * dy;
            if (d < best) {
                best = d;
                out = {x, y};
            }
        }
    }
    return out;
}

}  // namespace pat::mapdata
