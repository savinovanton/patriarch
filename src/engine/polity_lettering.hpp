#pragma once

#include "pat/engine/terrain.hpp"
#include "pat/mapdata/map_places.hpp"

#include <span>
#include <vector>

namespace pat::engine::detail {

struct PolityLettering {
    Vec3 start{};
    Vec3 middle{};
    Vec3 end{};
    float area = 0.0f;
};

inline std::vector<PolityLettering> polity_lettering(const mapdata::MapData& map,
                                                     const HeightfieldPicker& picker,
                                                     std::span<const std::uint16_t> region_of,
                                                     std::size_t region_count) {
    const auto paths = mapdata::polity_lettering(map, region_of, region_count);
    std::vector<PolityLettering> result(paths.size());
    const bool complete_surface = map.heights.size() == map.pixel_count() &&
                                  (map.water_body.empty() || map.water_body.size() == map.pixel_count());
    const auto elevated = [&](mapdata::RasterPoint point) {
        const float x = static_cast<float>(point.x), y = static_cast<float>(point.y);
        return Vec3{x, y, (complete_surface ? picker.height_at(x, y) : 0.0f) + 2.0f};
    };
    for (std::size_t group = 1; group < paths.size(); ++group) {
        const auto& path = paths[group];
        if (path.area > 0.0f) {
            result[group] = {elevated(path.start), elevated(path.middle), elevated(path.end), path.area};
        }
    }
    return result;
}

}  // namespace pat::engine::detail
