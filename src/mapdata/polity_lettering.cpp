#include "pat/mapdata/map_places.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "raster_label.hpp"

namespace pat::mapdata {

namespace {

struct Component {
    double area = 0.0, x = 0.0, y = 0.0, xx = 0.0, xy = 0.0, yy = 0.0;
    double min_x = std::numeric_limits<double>::max(), min_y = min_x;
    double max_x = 0.0, max_y = 0.0;
};

struct Candidate {
    RasterPoint point{};
    double distance = std::numeric_limits<double>::max();
};

double square_sum(double n) {
    return n * (4.0 * n * n - 1.0) / 12.0;  // sum of pixel-centre squares [0,n)
}

}  // namespace

// CPU/load-time only. Runs, rather than a second full raster or a per-pixel flood queue,
// retain four-connected topology. Ties follow raster order, independently of province order.
// area counts all owned land; the path uses only the largest connected landmass.
// middle is the evaluated midpoint of the quadratic path, NEVER its Bezier control point.
std::vector<PolityLetteringPath>
polity_lettering(const MapData& map, std::span<const std::uint16_t> region_of, std::size_t region_count) {
    std::vector<PolityLetteringPath> result(region_count);
    const std::size_t pixels = map.pixel_count();
    if (region_count <= 1 || map.width == 0 || map.height == 0 || map.provinces.size() != pixels) {
        return result;
    }
    const bool complete_water = map.water_body.size() == pixels;
    const bool complete_heights = map.heights.size() == pixels;
    const auto owner = [&](std::uint32_t x, std::uint32_t y) -> std::uint16_t {
        const std::size_t i = map.index(x, y);
        const auto province = map.provinces[i];
        const std::size_t region = province < region_of.size() ? region_of[province] : 0U;
        const bool land =
            complete_water ? map.is_land(i) : !complete_heights || map.heights[i] > map.sea_level;
        if (region == 0 || region >= region_count || !land) {
            return 0;
        }
        return static_cast<std::uint16_t>(region);
    };

    using raster::detail::find_root;
    using raster::detail::Run;
    std::vector<Run> runs;
    std::vector<std::uint32_t> parents;
    std::vector<std::size_t> rows(static_cast<std::size_t>(map.height) + 1);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        rows[y] = runs.size();
        for (std::uint32_t x = 0; x < map.width;) {
            const auto group = owner(x, y);
            const auto begin = x++;
            while (x < map.width && owner(x, y) == group) {
                ++x;
            }
            if (group == 0) {
                continue;
            }
            if (runs.size() >= std::numeric_limits<std::uint32_t>::max()) {
                return result;
            }
            parents.push_back(static_cast<std::uint32_t>(runs.size()));
            runs.push_back({begin, x, group});
        }
        if (y > 0) {
            raster::detail::join_rows(runs, parents, rows[y - 1], rows[y], rows[y], runs.size());
        }
    }
    rows[map.height] = runs.size();
    std::vector<std::uint64_t> component_area(runs.size());
    std::vector<std::uint64_t> total_area(region_count);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const auto root = find_root(parents, static_cast<std::uint32_t>(i));
        parents[i] = root;
        const auto length = runs[i].x1 - runs[i].x0;
        component_area[root] += length;
        total_area[runs[i].value] += length;
    }
    const std::size_t absent = runs.size();
    std::vector<std::size_t> largest(region_count, absent);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (component_area[i] == 0) {
            continue;
        }
        const auto group = runs[i].value;
        if (largest[group] == absent || component_area[i] > component_area[largest[group]]) {
            largest[group] = i;
        }
    }
    std::vector<Component> components(region_count);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::size_t i = rows[y]; i < rows[y + 1]; ++i) {
            const Run& run = runs[i];
            if (parents[i] != largest[run.value]) {
                continue;
            }
            auto& c = components[run.value];
            const double n = run.x1 - run.x0, py = static_cast<double>(y) + 0.5;
            const double sx = n * (static_cast<double>(run.x0) + run.x1) * 0.5;
            c.area += n;
            c.x += sx;
            c.y += n * py;
            c.xx += square_sum(run.x1) - square_sum(run.x0);
            c.xy += sx * py;
            c.yy += n * py * py;
            c.min_x = std::min(c.min_x, static_cast<double>(run.x0));
            c.max_x = std::max(c.max_x, static_cast<double>(run.x1));
            c.min_y = std::min(c.min_y, static_cast<double>(y));
            c.max_y = std::max(c.max_y, static_cast<double>(y + 1));
        }
    }

    // At most 8x8 representatives plus the nearest owned pixel to the true area centroid.
    // Representatives are found from selected component runs, so a detached island in a
    // concavity cannot masquerade as the mainland's centre.
    using Candidates = std::array<Candidate, 65>;
    std::vector<Candidates> candidates(region_count);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::size_t i = rows[y]; i < rows[y + 1]; ++i) {
            const Run& run = runs[i];
            if (parents[i] != largest[run.value]) {
                continue;
            }
            const auto& c = components[run.value];
            const double cx = c.x / c.area, cy = c.y / c.area;
            const auto consider = [&](std::size_t slot, double target_x, double target_y) {
                const double px = std::clamp(std::floor(target_x),
                                             static_cast<double>(run.x0),
                                             static_cast<double>(run.x1 - 1)) +
                                  0.5;
                const double py = static_cast<double>(y) + 0.5;
                const double distance = (px - target_x) * (px - target_x) + (py - target_y) * (py - target_y);
                auto& candidate = candidates[run.value][slot];
                if (distance < candidate.distance) {
                    candidate = {{px, py}, distance};
                }
            };
            consider(64, cx, cy);
            const auto row =
                std::min(7U, static_cast<unsigned>((y + 0.5 - c.min_y) * 8 / (c.max_y - c.min_y)));
            for (unsigned column = 0; column < 8; ++column) {
                const double tx = c.min_x + (column + 0.5) * (c.max_x - c.min_x) / 8;
                const double ty = c.min_y + (row + 0.5) * (c.max_y - c.min_y) / 8;
                consider(row * 8 + column, tx, ty);
            }
        }
    }

    for (std::size_t group = 1; group < region_count; ++group) {
        const auto& c = components[group];
        if (c.area < 6.0) {
            continue;
        }
        const double cx = c.x / c.area, cy = c.y / c.area;
        const double xx = c.xx / c.area - cx * cx, xy = c.xy / c.area - cx * cy;
        const double yy = c.yy / c.area - cy * cy;
        const double principal = 0.5 * std::atan2(2.0 * xy, xx - yy);
        const double scale = std::hypot(c.max_x - c.min_x, c.max_y - c.min_y);
        const auto owned = [&](double x, double y) {
            return x >= 0.0 && y >= 0.0 && x < map.width && y < map.height &&
                   static_cast<std::size_t>(
                       owner(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y))) == group;
        };
        const auto safe = [&](RasterPoint p) {
            // A subpixel corridor prevents diagonal corner hops and crossing a one-pixel strait.
            for (const double dx : {-0.75, 0.0, 0.75}) {
                for (const double dy : {-0.75, 0.0, 0.75}) {
                    if (!owned(p.x + dx, p.y + dy)) {
                        return false;
                    }
                }
            }
            return true;
        };
        double best_score = 0.0;
        for (const auto& candidate : candidates[group]) {
            if (candidate.distance == std::numeric_limits<double>::max() || !safe(candidate.point)) {
                continue;
            }
            for (const double angle :
                 {principal, principal - 0.18, principal + 0.18, principal - 0.36, principal + 0.36, 0.0}) {
                double dx = std::cos(angle), dy = std::sin(angle);
                if (dx < 0.0) {
                    dx = -dx;
                    dy = -dy;
                }
                for (const double bend : {0.0, -0.2, 0.2, -0.4, 0.4}) {
                    const double curvature = bend / scale;
                    const auto point = [&](double t) {
                        return RasterPoint{candidate.point.x + dx * t - dy * curvature * t * t,
                                           candidate.point.y + dy * t + dx * curvature * t * t};
                    };
                    const auto extend = [&](double sign) {
                        double t = 0.0;
                        while (std::abs(t) + 0.5 <= scale * 0.6 && safe(point(t + sign * 0.5))) {
                            t += sign * 0.5;
                        }
                        return t;
                    };
                    const double first = extend(-1.0) + 0.75;
                    const double last = extend(1.0) - 0.75;
                    if (last - first < 4.0) {
                        continue;
                    }
                    const RasterPoint middle = point((first + last) * 0.5);
                    const double centrality = std::hypot(middle.x - cx, middle.y - cy) / scale;
                    const double score = (last - first) / (1.0 + 0.08 * std::abs(bend) + 0.08 * centrality);
                    if (score <= best_score) {
                        continue;
                    }
                    result[group] = {
                        point(first), middle, point(last), static_cast<float>(total_area[group])};
                    best_score = score;
                }
            }
        }
    }
    return result;
}

}  // namespace pat::mapdata
