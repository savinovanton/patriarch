#include "pat/engine/smoke_mist.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pat::engine {

namespace {

float smooth(float a, float b, float x) noexcept {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float unit_hash(std::uint32_t a, std::uint32_t b) noexcept {
    std::uint32_t h = a * 0x9E3779B1U ^ (b + 0x7F4A7C15U) * 0x85EBCA6BU;
    h ^= h >> 15U;
    h *= 0x2C1B3C6DU;
    h ^= h >> 13U;
    return static_cast<float>(h & 0xFFFFFFU) / 16777215.0f;
}

}  // namespace

float puff_distance_fade(float texel_pixels, float fade_pixels, float full_pixels) noexcept {
    return smooth(fade_pixels, full_pixels, texel_pixels);
}

float smoke_density(float winter) noexcept {
    return 0.35f + 0.6f * std::clamp(winter, 0.0f, 1.0f);
}

float mist_strength(float sun_elevation_deg, float winter, float autumn) noexcept {
    const float low_sun = 1.0f - smooth(14.0f, 34.0f, sun_elevation_deg);
    const float night = 0.3f + 0.7f * smooth(-6.0f, 3.0f, sun_elevation_deg);
    const float season =
        (1.0f - 0.55f * std::clamp(winter, 0.0f, 1.0f)) * (1.0f + 0.3f * std::clamp(autumn, 0.0f, 1.0f));
    return std::clamp(low_sun * night * season, 0.0f, 1.0f);
}

PuffMesh build_puff_mesh() {
    PuffMesh m;
    const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    for (std::size_t i = 0; i < 4; ++i) {
        ModelVertex v;
        v.x = corners[i][0];
        v.y = corners[i][1];
        m.vertices[i] = v;
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.range = ModelMeshRange{0, 6, 0};
    return m;
}

std::vector<MistSite> layout_mist_sites(const mapdata::MapData& map, std::span<const RiverVertex> rivers) {
    std::vector<MistSite> sites;
    // Rivers: one patch per kMistSpacing along the left-bank vertex (the centre line is between the two).
    float next_along = 0.0f;
    for (const RiverVertex& v : rivers) {
        if (v.side > 0.0f) {
            continue;
        }
        if (v.along < next_along - kMistSpacing * 4.0f) {
            next_along = 0.0f;  // a new river starts again from its source
        }
        if (v.along < next_along) {
            continue;
        }
        next_along = v.along + kMistSpacing;
        MistSite s;
        s.x = v.x;
        s.y = v.y;
        s.tx = v.tx;
        s.ty = v.ty;
        s.length = kMistSpacing * 0.75f;
        s.seed = unit_hash(static_cast<std::uint32_t>(v.x * 4.0f), static_cast<std::uint32_t>(v.y * 4.0f));
        s.kind = 0.0f;
        s.width = std::clamp(v.half_width / 1.5f, 0.25f, 1.0f);
        sites.push_back(s);
    }
    // Lakes (bodies with a level of their own): the shore cells of a coarse grid, a little inside the water.
    if (map.has_water_mask() && map.width > 0 && map.height > 0) {
        const int w = static_cast<int>(map.width);
        const int h = static_cast<int>(map.height);
        const auto body_at = [&](int x, int y) -> std::uint16_t {
            if (x < 0 || y < 0 || x >= w || y >= h) {
                return 0;
            }
            return map.water_body[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) +
                                  static_cast<std::size_t>(x)];
        };
        const int step = kLakeShoreStep;
        for (int y = step / 2; y < h; y += step) {
            for (int x = step / 2; x < w; x += step) {
                const std::uint16_t body = body_at(x, y);
                if (body == 0 || !map.water_surfaces[static_cast<std::size_t>(body) - 1].own_level) {
                    continue;
                }
                int away_x = 0;
                int away_y = 0;
                for (const auto& d : {std::pair{1, 0}, std::pair{-1, 0}, std::pair{0, 1}, std::pair{0, -1}}) {
                    if (body_at(x + d.first * step, y + d.second * step) != body) {
                        away_x -= d.first;
                        away_y -= d.second;
                    }
                }
                if (away_x == 0 && away_y == 0) {
                    continue;  // not at the shore
                }
                MistSite s;
                const float seed = unit_hash(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
                s.x = static_cast<float>(x);
                s.y = static_cast<float>(y);
                // Stretched along the shore: perpendicular to the direction towards land.
                const float n = std::sqrt(static_cast<float>(away_x * away_x + away_y * away_y));
                s.tx = -static_cast<float>(away_y) / n;
                s.ty = static_cast<float>(away_x) / n;
                s.length = static_cast<float>(step) * 0.7f;
                s.seed = seed;
                s.kind = 1.0f;
                s.width = 1.0f;
                sites.push_back(s);
            }
        }
    }
    if (sites.size() > kMaxMistSites) {  // thin evenly
        std::vector<MistSite> thinned;
        thinned.reserve(kMaxMistSites);
        const double stride = static_cast<double>(sites.size()) / static_cast<double>(kMaxMistSites);
        for (std::size_t i = 0; i < kMaxMistSites; ++i) {
            thinned.push_back(sites[static_cast<std::size_t>(static_cast<double>(i) * stride)]);
        }
        sites = std::move(thinned);
    }
    return sites;
}

}  // namespace pat::engine
