#pragma once

#include "pat/engine/road_traffic.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>

namespace pat::engine::detail {

inline std::uint64_t road_pixel_key(mapdata::PixelPoint point) noexcept {
    return (static_cast<std::uint64_t>(point.x) << 32U) | point.y;
}

// Built once per network consumer, never per frame. Only membership is observed, so the
// result is independent of road ordering. Unit diagonals need their own crossing test:
// their intersection can lie between pixel centres without sharing a vertex.
class RoadPathContext {
public:
    explicit RoadPathContext(std::span<const mapdata::RoadPolyline> roads) {
        std::map<std::uint64_t, std::size_t> owners;
        struct Diagonal {
            mapdata::PixelPoint a, b;
        };
        std::map<std::uint64_t, std::array<std::optional<Diagonal>, 2>> diagonals;
        for (std::size_t r = 0; r < roads.size(); ++r) {
            const auto& road = roads[r];
            if (road.points.empty()) {
                continue;
            }
            protect(road.points.front());
            protect(road.points.back());
            for (std::size_t i = 0; i < road.points.size(); ++i) {
                const auto p = road.points[i];
                const auto [owner, inserted] = owners.emplace(road_pixel_key(p), r);
                if (!inserted && owner->second != r) {
                    protect(p);
                }
                if (i == 0) {
                    continue;
                }
                const auto previous = road.points[i - 1];
                if (std::max(p.x, previous.x) - std::min(p.x, previous.x) != 1 ||
                    std::max(p.y, previous.y) - std::min(p.y, previous.y) != 1) {
                    continue;
                }
                const mapdata::PixelPoint cell{std::min(p.x, previous.x), std::min(p.y, previous.y)};
                auto& crossing = diagonals[road_pixel_key(cell)];
                const std::size_t orientation = (p.x > previous.x) == (p.y > previous.y) ? 0U : 1U;
                if (const auto& other = crossing[1U - orientation]) {
                    protect(p);
                    protect(previous);
                    protect(other->a);
                    protect(other->b);
                }
                crossing[orientation] = Diagonal{previous, p};
            }
            for (const auto ford : road.fords) {
                if (ford >= road.points.size()) {
                    continue;
                }
                const std::size_t first = ford == 0 ? 0 : ford - 1;
                const std::size_t last = std::min(static_cast<std::size_t>(ford) + 1, road.points.size() - 1);
                for (std::size_t i = first; i <= last; ++i) {
                    protect(road.points[i]);
                }
            }
        }
    }

    [[nodiscard]] bool protected_point(mapdata::PixelPoint point) const {
        return protected_.contains(road_pixel_key(point));
    }

private:
    void protect(mapdata::PixelPoint point) { protected_.insert(road_pixel_key(point)); }
    std::set<std::uint64_t> protected_;
};

// Traffic still refuses malformed/unvalidated chains. A large gap must not acquire moving
// instances merely because the display path can represent a long straight ribbon.
inline bool checked_road_chain(std::span<const mapdata::PixelPoint> path) {
    if (path.size() < 2) {
        return false;
    }
    constexpr std::uint32_t extent = 65535;  // build_road_network's coordinate range
    for (std::size_t i = 0; i < path.size(); ++i) {
        const auto p = path[i];
        if (p.x >= extent || p.y >= extent) {
            return false;
        }
        if (i == 0) {
            continue;
        }
        const auto previous = path[i - 1];
        const auto dx = std::max(p.x, previous.x) - std::min(p.x, previous.x);
        const auto dy = std::max(p.y, previous.y) - std::min(p.y, previous.y);
        if (dx > 1 || dy > 1 || (dx == 0 && dy == 0)) {
            return false;
        }
    }
    return true;
}

// The curve's whole control hull stays within +/-0.45 texel of its checked corner's
// pixel centre. The incoming/outgoing step also caps its radius, so neighbouring
// fillets cannot overlap, even on a short segment between two turns. Sparse display
// inputs never gain a larger shortcut merely because their segments are longer.
// Connections between curves remain on the original checked segments.
// No passability or graph rules are relaxed, and no jitter is introduced.
inline std::vector<RoadTrafficPoint> road_path(const mapdata::RoadPolyline& road,
                                               const RoadPathContext& context) {
    std::vector<RoadTrafficPoint> out;
    if (road.points.size() < 2) {
        return out;
    }
    out.reserve(road.points.size());
    const auto centre = [](mapdata::PixelPoint p) {
        return RoadTrafficPoint{static_cast<float>(p.x) + 0.5f, static_cast<float>(p.y) + 0.5f, 0.0f};
    };
    const auto append = [&](RoadTrafficPoint p) {
        if (!out.empty()) {
            const auto& previous = out.back();
            const float length = std::hypot(p.x - previous.x, p.y - previous.y);
            if (length <= 0.0f) {
                return;
            }
            p.along = previous.along + length;
        }
        out.push_back(p);
    };
    append(centre(road.points.front()));
    for (std::size_t i = 1; i + 1 < road.points.size(); ++i) {
        const auto p = centre(road.points[i]);
        if (context.protected_point(road.points[i])) {
            append(p);
            continue;
        }
        const auto a = centre(road.points[i - 1]);
        const auto b = centre(road.points[i + 1]);
        float ax = p.x - a.x, ay = p.y - a.y;
        float bx = b.x - p.x, by = b.y - p.y;
        const float incoming = std::hypot(ax, ay), outgoing = std::hypot(bx, by);
        if (incoming <= 1.0e-6f || outgoing <= 1.0e-6f) {
            append(p);
            continue;
        }
        ax /= incoming;
        ay /= incoming;
        bx /= outgoing;
        by /= outgoing;
        if (std::abs(ax * by - ay * bx) <= 1.0e-6f) {
            append(p);
            continue;
        }
        const float radius = std::min({0.45f, 0.45f * incoming, 0.45f * outgoing});
        const RoadTrafficPoint entry{p.x - ax * radius, p.y - ay * radius, 0.0f};
        const RoadTrafficPoint exit{p.x + bx * radius, p.y + by * radius, 0.0f};
        append(entry);
        for (int step = 1; step <= 4; ++step) {
            const float t = static_cast<float>(step) * 0.25f, u = 1.0f - t;
            append({u * u * entry.x + 2.0f * u * t * p.x + t * t * exit.x,
                    u * u * entry.y + 2.0f * u * t * p.y + t * t * exit.y,
                    0.0f});
        }
    }
    append(centre(road.points.back()));
    return out;
}

}  // namespace pat::engine::detail
