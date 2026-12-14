#include "pat/engine/road_traffic.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace pat::engine {

namespace {

using mapdata::SettlementRank;

struct Route {
    const mapdata::RoadPolyline* road;
    std::uint64_t key;
    std::uint64_t priority;
};

float random_unit(core::Pcg32& random) {
    return static_cast<float>(random.next_u32() >> 8U) / 16777216.0f;
}

bool append_path(std::vector<RoadTrafficPoint>& points, std::span<const mapdata::PixelPoint> path) {
    const std::size_t base = points.size();
    if (path.size() < 2 || path.size() > std::numeric_limits<std::uint32_t>::max() - base) {
        return false;
    }
    constexpr std::uint32_t kMaxRoadMapExtent = 65535;  // build_road_network's coordinate range.
    float along = 0.0f;
    for (const auto& pixel : path) {
        if (pixel.x >= kMaxRoadMapExtent || pixel.y >= kMaxRoadMapExtent) {
            points.resize(base);
            return false;
        }
        const float x = static_cast<float>(pixel.x) + 0.5f;
        const float y = static_cast<float>(pixel.y) + 0.5f;
        if (points.size() > base) {
            const auto& previous = points.back();
            const float dx = std::abs(x - previous.x);
            const float dy = std::abs(y - previous.y);
            along += std::hypot(dx, dy);
            if (dx > 1.0f || dy > 1.0f || along <= previous.along) {
                points.resize(base);
                return false;
            }
        }
        points.push_back({x, y, along});
    }
    return true;
}

RoadTrafficSite make_site(std::span<const RoadTrafficPoint> path,
                          std::uint32_t base,
                          RoadTrafficKind kind,
                          float from,
                          float to,
                          core::Pcg32& random) {
    const auto first = std::ranges::upper_bound(path, from, {}, &RoadTrafficPoint::along) - 1;
    const auto last = std::ranges::lower_bound(path, to, {}, &RoadTrafficPoint::along);
    float min_x = first->x;
    float max_x = min_x;
    float min_y = first->y;
    float max_y = min_y;
    for (auto point = first + 1; point <= last; ++point) {
        min_x = std::min(min_x, point->x);
        max_x = std::max(max_x, point->x);
        min_y = std::min(min_y, point->y);
        max_y = std::max(max_y, point->y);
    }
    constexpr std::array<float, kRoadTrafficKindCount> kSpeeds = {0.38f, 0.38f, 0.17f, 0.12f};
    constexpr std::array<float, kRoadTrafficKindCount> kScales = {0.60f, 0.60f, 0.36f, 0.43f};
    const auto model = static_cast<std::size_t>(kind);
    return {.first = base + static_cast<std::uint32_t>(first - path.begin()),
            .last = base + static_cast<std::uint32_t>(last - path.begin()),
            .kind = kind,
            .seed = random_unit(random),
            .phase = random_unit(random),
            .speed = kSpeeds[model] * std::lerp(0.85f, 1.15f, random_unit(random)),
            .scale = kScales[model],
            .x = (min_x + max_x) * 0.5f,
            .y = (min_y + max_y) * 0.5f,
            .radius = std::hypot(max_x - min_x, max_y - min_y) * 0.5f};
}

}  // namespace

RoadTrafficLayout layout_road_traffic(std::span<const mapdata::RoadPolyline> roads,
                                      std::span<const mapdata::SettlementSite> settlements) {
    std::map<std::uint16_t, SettlementRank> ranks;
    for (const auto& settlement : settlements) {
        if (settlement.province != 0 && settlement.rank < SettlementRank::Count) {
            auto& rank = ranks[settlement.province];
            rank = std::max(rank, settlement.rank);
        }
    }
    const auto rank_of = [&](std::uint16_t province) {
        const auto rank = ranks.find(province);
        return rank == ranks.end() ? SettlementRank::Village : rank->second;
    };

    std::vector<Route> routes;
    routes.reserve(roads.size());
    for (const auto& road : roads) {
        const std::uint64_t key = (static_cast<std::uint64_t>(road.connection.a) << 16U) | road.connection.b;
        auto seed = key;
        routes.push_back({&road, key, core::split_mix64_next(seed)});
    }
    // Sample all parts of the map when routes alone can exhaust the drawing budget.
    std::ranges::sort(routes, {}, &Route::priority);

    RoadTrafficLayout out;
    const auto keep = [&](const RoadTrafficSite& site) {
        out.sites.push_back(site);
        ++out.capacities[static_cast<std::size_t>(site.kind)];
    };
    std::array<std::vector<RoadTrafficSite>, 2> extras;
    for (const auto& route : routes) {
        if (out.sites.size() == kMaxRoadTrafficInstances) {
            break;
        }
        const auto base = static_cast<std::uint32_t>(out.points.size());
        if (!append_path(out.points, route.road->points)) {
            continue;
        }
        const auto path = std::span<const RoadTrafficPoint>(out.points).subspan(base);
        const auto& connection = route.road->connection;
        const auto a = rank_of(connection.a);
        const auto b = rank_of(connection.b);
        const bool busy = std::max(a, b) >= SettlementRank::Town;
        const bool rural = std::min(a, b) <= SettlementRank::Sloboda;
        core::Pcg32 random(route.key, 0);
        const bool busier_start = a == b ? random.bounded(2) == 0 : a > b;
        const float length = path.back().along;
        const auto local_site = [&](RoadTrafficKind kind, bool start) {
            const float near = std::min(1.0f, length * 0.125f);
            const float far =
                std::min(busy && kind == RoadTrafficKind::Pedestrians ? 9.0f : 6.0f, length * 0.5f);
            return start ? make_site(path, base, kind, near, far, random)
                         : make_site(path, base, kind, length - far, length - near, random);
        };
        if (connection.kind == mapdata::RoadKind::Tract) {
            const float half_reach = std::min(10.0f, length * 0.4f);
            keep(make_site(path,
                           base,
                           RoadTrafficKind::Cart,
                           length * 0.5f - half_reach,
                           length * 0.5f + half_reach,
                           random));
            if (busy) {
                extras[0].push_back(local_site(RoadTrafficKind::Pedestrians, busier_start));
            }
            if (rural || std::min(a, b) >= SettlementRank::Town) {
                extras[busy ? 1 : 0].push_back(
                    local_site(rural ? RoadTrafficKind::Herd : RoadTrafficKind::Pedestrians, !busier_start));
            }
        } else {
            const bool herd = rural && random.bounded(3) == 0;
            keep(herd ? local_site(RoadTrafficKind::Herd, !busier_start)
                      : local_site(RoadTrafficKind::Pedestrians, busier_start));
            if (busy) {
                const auto kind = !herd && rural ? RoadTrafficKind::Herd : RoadTrafficKind::Pedestrians;
                extras[0].push_back(local_site(kind, herd ? busier_start : !busier_start));
            }
        }
    }

    // Give each route one site before drawing more traffic on any route.
    for (const auto& round : extras) {
        for (const auto& site : round) {
            if (out.sites.size() == kMaxRoadTrafficInstances) {
                break;
            }
            keep(site);
        }
    }
    out.capacities[static_cast<std::size_t>(RoadTrafficKind::Sleigh)] =
        out.capacities[static_cast<std::size_t>(RoadTrafficKind::Cart)];
    return out;
}

}  // namespace pat::engine
