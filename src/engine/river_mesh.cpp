#include "pat/engine/river_mesh.hpp"

#include <algorithm>
#include <cmath>

#include "road_path.hpp"

namespace pat::engine {

namespace {

struct P {
    float x;
    float y;
    float w;  ///< Half width, texels.
    float along = 0.0f;
};

float road_half_width(bool tract) {
    return tract ? 0.42f : 0.22f;
}

P road_point(mapdata::PixelPoint point, float half_width) {
    return {static_cast<float>(point.x) + 0.5f, static_cast<float>(point.y) + 0.5f, half_width};
}

/// One Chaikin pass: every segment is replaced by its 1/4 and 3/4 points; the two ends stay.
std::vector<P> chaikin(const std::vector<P>& in) {
    if (in.size() < 3) {
        return in;
    }
    std::vector<P> out;
    out.reserve(in.size() * 2);
    out.push_back(in.front());
    for (std::size_t k = 0; k + 1 < in.size(); ++k) {
        const P& a = in[k];
        const P& b = in[k + 1];
        const auto mix = [&](float t) {
            return P{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t};
        };
        if (k > 0) {
            out.push_back(mix(0.25f));
        }
        if (k + 2 < in.size()) {
            out.push_back(mix(0.75f));
        }
    }
    out.push_back(in.back());
    return out;
}

float seed_of(std::uint16_t id) {
    std::uint32_t h = static_cast<std::uint32_t>(id) * 0x9E3779B1U;
    h ^= h >> 15U;
    h *= 0x2C1B3C6DU;
    h ^= h >> 12U;
    return static_cast<float>(h & 0xFFFFU) / 65535.0f;
}

void append_strip(RiverMesh& mesh, std::span<const P> points, float seed, bool stored_along = false) {
    const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
    float along = 0.0f;
    for (std::size_t k = 0; k < points.size(); ++k) {
        const P& prev = points[k > 0 ? k - 1 : 0];
        const P& next = points[std::min(k + 1, points.size() - 1)];
        float tx = next.x - prev.x;
        float ty = next.y - prev.y;
        const float len = std::hypot(tx, ty);
        if (len > 1e-6f) {
            tx /= len;
            ty /= len;
        } else {
            tx = 1.0f;
            ty = 0.0f;
        }
        if (stored_along) {
            along = points[k].along;
        } else if (k > 0) {
            along += std::hypot(points[k].x - points[k - 1].x, points[k].y - points[k - 1].y);
        }
        for (const float side : {-1.0f, 1.0f}) {
            mesh.vertices.push_back(
                RiverVertex{points[k].x, points[k].y, tx, ty, points[k].w, along, side, seed});
        }
    }
    for (std::uint32_t k = 0; k + 1 < static_cast<std::uint32_t>(points.size()); ++k) {
        const std::uint32_t a = base + 2 * k;
        mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
    }
}

}  // namespace

float river_width_texels(std::uint8_t width_class) noexcept {
    return 0.3f + 0.1f * static_cast<float>(width_class);
}

RiverMesh build_river_mesh(std::span<const mapdata::River> rivers) {
    RiverMesh mesh;
    constexpr float kSub = static_cast<float>(mapdata::kRiverSubpixel);
    for (std::size_t river_index = 0; river_index < rivers.size(); ++river_index) {
        const mapdata::River& river = rivers[river_index];
        if (river.points.size() < 2) {
            continue;
        }
        std::vector<P> pts;
        pts.reserve(river.points.size());
        for (const mapdata::RiverPoint& p : river.points) {
            pts.push_back(P{static_cast<float>(p.x) / kSub,
                            static_cast<float>(p.y) / kSub,
                            0.5f * river_width_texels(p.width_class)});
        }
        pts = chaikin(pts);

        // Split long segments so the strip can follow the relief.
        std::vector<P> fine;
        fine.reserve(pts.size());
        fine.push_back(pts.front());
        for (std::size_t k = 1; k < pts.size(); ++k) {
            const P& a = pts[k - 1];
            const P& b = pts[k];
            const float len = std::hypot(b.x - a.x, b.y - a.y);
            const int parts = std::max(1, static_cast<int>(std::ceil(len / kRiverMaxSegment)));
            for (int i = 1; i <= parts; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(parts);
                fine.push_back(P{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t});
            }
        }

        const float seed = seed_of(river.id);
        const std::size_t first_vertex = mesh.vertices.size();
        append_strip(mesh, fine, seed);
        mesh.strips.push_back({river_index, first_vertex, mesh.vertices.size()});
    }
    return mesh;
}

RiverMesh build_road_mesh(std::span<const mapdata::RoadPolyline> roads) {
    RiverMesh mesh;
    const detail::RoadPathContext context(roads);
    for (const auto& road : roads) {
        if (road.points.size() < 2) {
            continue;
        }
        const bool tract = road.connection.kind == mapdata::RoadKind::Tract;
        const float half_width = road_half_width(tract);
        const auto path = detail::road_path(road, context);
        if (path.size() < 2) {
            continue;
        }
        std::vector<P> points;
        points.reserve(path.size());
        for (const auto& p : path) {
            points.push_back({p.x, p.y, half_width, p.along});
        }
        append_strip(mesh, points, tract ? 1.0f : 0.0f, true);
    }
    return mesh;
}

RiverMesh build_road_crossing_mesh(std::span<const mapdata::RoadPolyline> roads) {
    RiverMesh mesh;
    for (const auto& road : roads) {
        if (road.points.size() < 2 || road.fords.empty()) {
            continue;
        }
        auto fords = road.fords;
        std::sort(fords.begin(), fords.end());
        const auto end_ford =
            std::unique(fords.begin(), std::lower_bound(fords.begin(), fords.end(), road.points.size()));
        const bool tract = road.connection.kind == mapdata::RoadKind::Tract;
        constexpr float kFordExtraHalfWidth = 0.15f;
        const float half_width = road_half_width(tract) + kFordExtraHalfWidth;
        std::vector<P> points;
        for (auto ford = fords.begin(); ford != end_ford;) {
            const std::size_t first = *ford++;
            std::size_t last = first;
            while (ford != end_ford && *ford == last + 1) {
                last = *ford++;
            }

            const std::size_t first_bank = first == 0 ? 0 : first - 1;
            const std::size_t last_bank = std::min(last + 1, road.points.size() - 1);
            points.clear();
            for (std::size_t i = first_bank; i <= last_bank; ++i) {
                points.push_back(road_point(road.points[i], half_width));
            }

            const std::size_t base = mesh.vertices.size();
            append_strip(mesh, points, tract ? 1.0f : 0.0f);
            const float length = mesh.vertices.back().along;
            if (length > 0.0f) {
                for (RiverVertex& v : std::span(mesh.vertices).subspan(base)) {
                    v.along /= length;
                }
            }
        }
    }
    return mesh;
}

}  // namespace pat::engine
