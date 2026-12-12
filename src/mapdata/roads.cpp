#include "pat/mapdata/roads.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <limits>
#include <queue>
#include <tuple>

namespace pat::mapdata {
namespace {

constexpr std::uint64_t kBlocked = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint32_t kNoParent = std::numeric_limits<std::uint32_t>::max();

/// Shared by edge evaluation and reconstruction: drawing gets exactly the checked pixel chain.
template <class Visit>
bool walk_segment(PixelPoint from, PixelPoint to, Visit visit) {
    auto x = static_cast<std::int32_t>(from.x);
    auto y = static_cast<std::int32_t>(from.y);
    const auto tx = static_cast<std::int32_t>(to.x);
    const auto ty = static_cast<std::int32_t>(to.y);
    const auto dx = std::abs(tx - x);
    const auto dy = -std::abs(ty - y);
    const int sx = x < tx ? 1 : -1;
    const int sy = y < ty ? 1 : -1;
    auto error = dx + dy;
    for (;;) {
        if (!visit(PixelPoint{static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)})) {
            return false;
        }
        if (x == tx && y == ty) {
            return true;
        }
        const auto twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x += sx;
        }
        if (twice <= dx) {
            error += dx;
            y += sy;
        }
    }
}

class TerrainCosts {
public:
    TerrainCosts(const MapData& map, const RoadBuildParams& params, std::span<const std::uint8_t> rivers)
        : map_(map), params_(params), rivers_(rivers) {}

    bool passable(PixelPoint p) const {
        return road_pixel_passable(map_, p, params_.max_ford_class, rivers_);
    }

    std::uint64_t segment(PixelPoint from, PixelPoint to) const {
        std::uint64_t cost = 0;
        PixelPoint previous = from;
        const bool ok = walk_segment(from, to, [&](PixelPoint p) {
            if (!passable(p)) {
                return false;
            }
            if (p == previous) {
                return true;
            }
            const bool diagonal = p.x != previous.x && p.y != previous.y;
            if (diagonal && (!passable({p.x, previous.y}) || !passable({previous.x, p.y}))) {
                return false;  // no cutting water/channel corners
            }
            const auto i = map_.index(p.x, p.y);
            const auto before = map_.index(previous.x, previous.y);
            const auto rise = static_cast<std::uint64_t>(
                std::abs(static_cast<int>(map_.heights[i]) - static_cast<int>(map_.heights[before])));
            const std::uint64_t distance = diagonal ? 1414 : 1000;
            // rise * metres/unit * 1000 <= run * max_grade_pm; both in milli-metres.
            const auto rise_milli = rise * map_.metres_per_unit_milli;
            if (rise_milli * 1000 > distance * params_.metres_per_px * params_.max_grade_pm) {
                return false;
            }
            const auto forest = map_.vegetation.at(Vegetation::Conifer, p.x, p.y, map_.width) +
                                map_.vegetation.at(Vegetation::Birch, p.x, p.y, map_.width);
            const auto bog = map_.vegetation.at(Vegetation::Bog, p.x, p.y, map_.width);
            const auto material = static_cast<Material>(map_.materials[i]);
            const std::uint64_t penalty =
                static_cast<std::uint64_t>(forest + 4 * bog) + (material == Material::Forest ? 200U : 0U) +
                (material == Material::Rock || material == Material::Snow ? 400U : 0U) +
                (!rivers_.empty() && rivers_[i] != 0 ? 4000U : 0U);
            cost += distance + distance * penalty / 1000 + 4 * rise_milli / params_.metres_per_px;
            previous = p;
            return true;
        });
        return ok ? cost : kBlocked;
    }

private:
    const MapData& map_;
    const RoadBuildParams& params_;
    std::span<const std::uint8_t> rivers_;
};

std::vector<std::uint32_t>
axis(std::uint32_t a, std::uint32_t b, std::uint32_t size, std::uint32_t padding, std::uint32_t step) {
    const auto low = std::min(a, b) > padding ? std::min(a, b) - padding : 0;
    const auto high = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(size - 1, static_cast<std::uint64_t>(std::max(a, b)) + padding));
    std::vector<std::uint32_t> out{a, b, high};
    for (auto v = low; v <= high; v += step) {
        out.push_back(v);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::uint64_t heuristic(PixelPoint a, PixelPoint b) {
    const auto dx = std::max(a.x, b.x) - std::min(a.x, b.x);
    const auto dy = std::max(a.y, b.y) - std::min(a.y, b.y);
    return 1000ULL * std::max(dx, dy) + 414ULL * std::min(dx, dy);
}

bool route(const MapData& map,
           const RoadConnection& connection,
           const RoadBuildParams& params,
           const TerrainCosts& terrain,
           RoadPolyline& road,
           RoadFailure& failure) {
    const auto start = connection.start;
    const auto end = connection.end;
    if (start.x >= map.width || end.x >= map.width || start.y >= map.height || end.y >= map.height ||
        start == end || !terrain.passable(start) || !terrain.passable(end)) {
        failure = RoadFailure::InvalidEndpoint;
        return false;
    }
    const auto extent = std::max(std::max(start.x, end.x) - std::min(start.x, end.x),
                                 std::max(start.y, end.y) - std::min(start.y, end.y));
    const auto padded = std::min<std::uint64_t>(std::max(map.width, map.height),
                                                static_cast<std::uint64_t>(extent) + 2ULL * params.detour_px);
    const auto step = std::max(params.grid_step, static_cast<std::uint32_t>((padded + 253) / 254));
    const auto xs = axis(start.x, end.x, map.width, params.detour_px, step);
    const auto ys = axis(start.y, end.y, map.height, params.detour_px, step);
    const auto width = static_cast<std::uint32_t>(xs.size());
    const auto index_of = [&](PixelPoint p) {
        return static_cast<std::uint32_t>(std::lower_bound(ys.begin(), ys.end(), p.y) - ys.begin()) * width +
               static_cast<std::uint32_t>(std::lower_bound(xs.begin(), xs.end(), p.x) - xs.begin());
    };
    const auto point_at = [&](std::uint32_t i) { return PixelPoint{xs[i % width], ys[i / width]}; };
    const auto begin = index_of(start);
    const auto goal = index_of(end);
    const auto count = xs.size() * ys.size();
    std::vector<std::uint64_t> costs(count, kBlocked);
    std::vector<std::uint32_t> parents(count, kNoParent);
    // Prefer larger g on equal f, then raster node id. Never depends on allocation addresses.
    using Item = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> open;
    costs[begin] = 0;
    open.emplace(heuristic(start, end), kBlocked, begin);
    constexpr std::array<std::pair<int, int>, 8> kDirections = {
        {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};
    std::uint32_t expanded = 0;
    bool found = false;
    while (!open.empty()) {
        const auto [f, reverse_cost, at] = open.top();
        open.pop();
        (void)f;
        const auto cost = kBlocked - reverse_cost;
        if (cost != costs[at]) {
            continue;
        }
        if (at == goal) {
            found = true;
            break;
        }
        if (expanded++ >= params.max_expansions) {
            failure = RoadFailure::SearchLimit;
            return false;
        }
        const auto p = point_at(at);
        for (const auto& [dx, dy] : kDirections) {
            const auto x = static_cast<int>(at % width) + dx;
            const auto y = static_cast<int>(at / width) + dy;
            if (x < 0 || y < 0 || x >= static_cast<int>(xs.size()) || y >= static_cast<int>(ys.size())) {
                continue;
            }
            const auto next = static_cast<std::uint32_t>(y) * width + static_cast<std::uint32_t>(x);
            const auto q = point_at(next);
            const auto edge = terrain.segment(p, q);
            if (edge != kBlocked && cost + edge < costs[next]) {
                costs[next] = cost + edge;
                parents[next] = at;
                open.emplace(costs[next] + heuristic(q, end), kBlocked - costs[next], next);
            }
        }
    }
    if (!found) {
        failure = RoadFailure::NoRoute;
        return false;
    }
    std::vector<PixelPoint> coarse;
    for (auto at = goal; at != kNoParent; at = parents[at]) {
        coarse.push_back(point_at(at));
    }
    std::reverse(coarse.begin(), coarse.end());
    road.connection = connection;
    road.points.push_back(start);
    for (std::size_t i = 1; i < coarse.size(); ++i) {
        walk_segment(coarse[i - 1], coarse[i], [&](PixelPoint p) {
            if (p != road.points.back()) {
                road.points.push_back(p);
            }
            return true;
        });
    }
    return true;
}

}  // namespace

bool road_pixel_passable(const MapData& map,
                         PixelPoint point,
                         std::uint8_t max_ford_class,
                         std::span<const std::uint8_t> river_ranks) {
    const auto i = map.index(point.x, point.y);
    return map.is_land(i) && (river_ranks.empty() || river_ranks[i] <= max_ford_class);
}

core::Result<RoadNetwork> build_road_network(const MapData& map,
                                             std::span<const RoadConnection> connections,
                                             const RoadBuildParams& params,
                                             std::span<const std::uint8_t> river_ranks) {
    if (map.width == 0 || map.height == 0 || map.width > 65535 || map.height > 65535 ||
        map.heights.size() != map.pixel_count() || map.materials.size() != map.pixel_count() ||
        (!map.water_body.empty() && map.water_body.size() != map.pixel_count()) ||
        (!river_ranks.empty() && river_ranks.size() != map.pixel_count()) || params.metres_per_px == 0 ||
        params.grid_step == 0 || params.grid_step > 65536 || params.max_expansions == 0 ||
        params.max_grade_pm > 1000) {
        return core::Result<RoadNetwork>::err({1, "Invalid road raster dimensions or routing parameters"});
    }
    const TerrainCosts terrain(map, params, river_ranks);
    RoadNetwork network;
    for (const auto& connection : connections) {
        RoadPolyline road;
        RoadFailure failure = RoadFailure::NoRoute;
        if (route(map, connection, params, terrain, road, failure)) {
            if (!river_ranks.empty()) {
                for (std::size_t i = 0; i < road.points.size(); ++i) {
                    if (river_ranks[map.index(road.points[i].x, road.points[i].y)] != 0) {
                        road.fords.push_back(static_cast<std::uint32_t>(i));
                    }
                }
            }
            network.roads.push_back(std::move(road));
        } else {
            network.unrouted.push_back({connection, failure});
        }
    }
    return core::Result<RoadNetwork>::ok(std::move(network));
}

}  // namespace pat::mapdata
