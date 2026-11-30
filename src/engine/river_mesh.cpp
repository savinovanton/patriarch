#include "pat/engine/river_mesh.hpp"

#include <algorithm>
#include <cmath>

namespace pat::engine {

namespace {

struct P {
    float x;
    float y;
    float w;  ///< Half width, texels.
};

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

}  // namespace

float river_width_texels(std::uint8_t width_class) noexcept {
    return 0.3f + 0.1f * static_cast<float>(width_class);
}

RiverMesh build_river_mesh(std::span<const mapdata::River> rivers) {
    RiverMesh mesh;
    constexpr float kSub = static_cast<float>(mapdata::kRiverSubpixel);
    for (const mapdata::River& river : rivers) {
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
        const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
        float along = 0.0f;
        for (std::size_t k = 0; k < fine.size(); ++k) {
            const P& prev = fine[k > 0 ? k - 1 : 0];
            const P& next = fine[std::min(k + 1, fine.size() - 1)];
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
            if (k > 0) {
                along += std::hypot(fine[k].x - fine[k - 1].x, fine[k].y - fine[k - 1].y);
            }
            for (const float side : {-1.0f, 1.0f}) {
                mesh.vertices.push_back(
                    RiverVertex{fine[k].x, fine[k].y, tx, ty, fine[k].w, along, side, seed});
            }
        }
        for (std::uint32_t k = 0; k + 1 < static_cast<std::uint32_t>(fine.size()); ++k) {
            const std::uint32_t a = base + 2 * k;
            mesh.indices.insert(mesh.indices.end(), {a, a + 1, a + 2, a + 1, a + 3, a + 2});
        }
    }
    return mesh;
}

}  // namespace pat::engine
