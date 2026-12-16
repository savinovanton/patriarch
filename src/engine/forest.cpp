#include "pat/engine/forest.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace pat::engine {

namespace {

std::size_t mesh_index(TreeKind kind, std::size_t lod) {
    return static_cast<std::size_t>(kind) * kTreeLodCount + lod;
}

}  // namespace

TreeMeshes build_tree_meshes() {
    TreeMeshes out;
    {  // Spruce: separated branch skirts, rotated between tiers, and a narrow leader.
        ModelMeshBuilder b(out.vertices, out.indices);
        b.trunk(0.045f, 0.25f);
        b.cone(6, 0.14f, 0.34f, 0.43f, 0.0f, 0.48f);
        b.cone(6, 0.37f, 0.27f, 0.66f, 0.52f, 0.56f);
        b.cone(6, 0.60f, 0.19f, 0.84f, 1.05f, 0.64f);
        b.cone(6, 0.79f, 0.10f, 1.00f, 0.26f, 0.72f);
        out.meshes[mesh_index(TreeKind::Spruce, 0)] = b.finish();
    }
    {  // Keep the tiered silhouette even when individual branches are subpixel.
        ModelMeshBuilder b(out.vertices, out.indices);
        b.cone(4, 0.14f, 0.34f, 0.49f, 0.0f, 0.48f);
        b.cone(4, 0.42f, 0.24f, 0.76f, 0.7f, 0.60f);
        b.cone(4, 0.69f, 0.14f, 1.00f, 0.2f, 0.72f);
        out.meshes[mesh_index(TreeKind::Spruce, 1)] = b.finish();
    }
    {  // Pine: a bare trunk under uneven, spreading crown lobes, rather than stacked balls.
        ModelMeshBuilder b(out.vertices, out.indices);
        b.trunk(0.04f, 0.62f);
        const std::pair<float, float> left[] = {{0.68f, 0.17f}};
        b.blob(6, 0.51f, left, 0.85f, 0.0f, 1.0f, {-0.08f, 0.01f, 0.0f});
        const std::pair<float, float> right[] = {{0.77f, 0.16f}};
        b.blob(6, 0.60f, right, 0.94f, 0.5f, 1.0f, {0.09f, -0.02f, 0.0f});
        const std::pair<float, float> leader[] = {{0.88f, 0.12f}};
        b.blob(6, 0.73f, leader, 1.00f, 0.2f, 1.0f, {-0.025f, 0.045f, 0.0f});
        out.meshes[mesh_index(TreeKind::Pine, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        const std::pair<float, float> left[] = {{0.68f, 0.18f}};
        b.blob(4, 0.51f, left, 0.88f, 0.0f, 1.0f, {-0.07f, 0.01f, 0.0f});
        const std::pair<float, float> right[] = {{0.83f, 0.17f}};
        b.blob(4, 0.63f, right, 1.00f, 0.5f, 1.0f, {0.07f, 0.0f, 0.0f});
        out.meshes[mesh_index(TreeKind::Pine, 1)] = b.finish();
    }
    {  // Birch: an upright leader and loose side foliage at unequal heights.
        ModelMeshBuilder b(out.vertices, out.indices);
        b.trunk(0.032f, 0.55f);
        const std::pair<float, float> left[] = {{0.51f, 0.15f}};
        b.blob(5, 0.30f, left, 0.76f, 0.3f, 1.0f, {-0.09f, 0.0f, 0.0f});
        const std::pair<float, float> right[] = {{0.66f, 0.15f}};
        b.blob(5, 0.42f, right, 0.90f, 0.8f, 1.0f, {0.09f, 0.025f, 0.0f});
        const std::pair<float, float> leader[] = {{0.82f, 0.14f}};
        b.blob(5, 0.59f, leader, 1.00f, 0.1f, 1.0f, {-0.025f, -0.025f, 0.0f});
        out.meshes[mesh_index(TreeKind::Birch, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        const std::pair<float, float> low[] = {{0.53f, 0.18f}};
        b.blob(4, 0.30f, low, 0.80f, 0.3f, 1.0f, {-0.06f, 0.0f, 0.0f});
        const std::pair<float, float> high[] = {{0.79f, 0.17f}};
        b.blob(4, 0.53f, high, 1.00f, 0.8f, 1.0f, {0.06f, 0.015f, 0.0f});
        out.meshes[mesh_index(TreeKind::Birch, 1)] = b.finish();
    }
    return out;
}

std::vector<std::uint32_t> build_canopy_texture() {
    // The highest of several overlapping, unevenly spaced crowns gives the texture its ridges and gaps.
    // Wrap the crown grid and the finite differences to keep both height and slope continuous.
    constexpr int kCrowns = 16;
    constexpr int kSize = kCanopyTextureSize;
    constexpr int kCell = kSize / kCrowns;
    struct Crown {
        float x, y, radius, height;
    };
    std::array<Crown, kCrowns * kCrowns> crowns{};
    core::Pcg32 rng(935, 36);
    const auto unit = [&rng] { return static_cast<float>(rng.next_u32() >> 16U) * (1.0f / 65536.0f); };
    for (Crown& crown : crowns) {
        crown = {0.15f + 0.7f * unit(), 0.15f + 0.7f * unit(), 0.65f + 0.4f * unit(), 0.4f + 0.6f * unit()};
    }

    std::vector<float> heights(static_cast<std::size_t>(kSize * kSize));
    const auto at = [&heights](int x, int y) -> float& {
        return heights[static_cast<std::size_t>(((y + kSize) % kSize) * kSize + (x + kSize) % kSize)];
    };
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float px = (static_cast<float>(x) + 0.5f) / kCell;
            const float py = (static_cast<float>(y) + 0.5f) / kCell;
            for (int cy = y / kCell - 1; cy <= y / kCell + 1; ++cy) {
                for (int cx = x / kCell - 1; cx <= x / kCell + 1; ++cx) {
                    const auto i = ((cy + kCrowns) % kCrowns) * kCrowns + (cx + kCrowns) % kCrowns;
                    const Crown& crown = crowns[static_cast<std::size_t>(i)];
                    const float dx = px - (static_cast<float>(cx) + crown.x);
                    const float dy = py - (static_cast<float>(cy) + crown.y);
                    const float h =
                        std::max(1.0f - (dx * dx + dy * dy) / (crown.radius * crown.radius), 0.0f);
                    at(x, y) = std::max(at(x, y), crown.height * h * h);
                }
            }
        }
    }

    const auto quantize = [](float x) {
        return static_cast<std::uint32_t>(std::lround(255.0f * std::clamp(x, 0.0f, 1.0f)));
    };
    std::vector<std::uint32_t> texels;
    texels.reserve(heights.size());
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float dx = at(x - 1, y) - at(x + 1, y);
            const float dy = at(x, y - 1) - at(x, y + 1);
            texels.push_back(quantize(0.5f + dx) | (quantize(0.5f + dy) << 8U) | (quantize(at(x, y)) << 16U) |
                             0xFF000000U);
        }
    }
    return texels;
}

ForestTexture build_forest_texture(const mapdata::MapData& map, std::span<const RiverVertex> river_vertices) {
    ForestTexture out;
    const mapdata::VegetationLayer& veg = map.vegetation;
    if (veg.empty() || map.width == 0 || map.height == 0) {
        return out;
    }
    out.cell = 1U << veg.shift;
    out.width = ((map.width - 1U) >> veg.shift) + 1U;
    out.height = ((map.height - 1U) >> veg.shift) + 1U;
    const std::size_t n = static_cast<std::size_t>(out.width) * out.height;
    for (const std::vector<std::uint8_t>& plane : veg.density) {
        if (plane.size() != n) {
            return out;  // inconsistent layer: no forest rather than a wrong one
        }
    }
    const auto plane = [&veg](mapdata::Vegetation v) -> const std::vector<std::uint8_t>& {
        return veg.density[static_cast<std::size_t>(v)];
    };
    out.texels.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.texels[i] = static_cast<std::uint32_t>(plane(mapdata::Vegetation::Conifer)[i]) |
                        (static_cast<std::uint32_t>(plane(mapdata::Vegetation::Birch)[i]) << 8U) |
                        (static_cast<std::uint32_t>(plane(mapdata::Vegetation::Bog)[i]) << 16U) |
                        (static_cast<std::uint32_t>(plane(mapdata::Vegetation::Farmland)[i]) << 24U);
    }

    // Clear the river banks: every cell whose area comes within the half width plus a margin of a ribbon
    // point keeps only its farmland. The ribbon points are at most kRiverMaxSegment apart, closer than the
    // radius.
    constexpr float kMargin = 0.75f;  // texels beyond the ribbon edge
    const float cell = static_cast<float>(out.cell);
    for (const RiverVertex& v : river_vertices) {
        const float r = v.half_width + kMargin + 0.5f * cell;
        const int x0 = std::max(static_cast<int>(std::floor((v.x - r) / cell)), 0);
        const int x1 =
            std::min(static_cast<int>(std::floor((v.x + r) / cell)), static_cast<int>(out.width) - 1);
        const int y0 = std::max(static_cast<int>(std::floor((v.y - r) / cell)), 0);
        const int y1 =
            std::min(static_cast<int>(std::floor((v.y + r) / cell)), static_cast<int>(out.height) - 1);
        for (int cy = y0; cy <= y1; ++cy) {
            for (int cx = x0; cx <= x1; ++cx) {
                const float dx = (static_cast<float>(cx) + 0.5f) * cell - v.x;
                const float dy = (static_cast<float>(cy) + 0.5f) * cell - v.y;
                if (dx * dx + dy * dy <= r * r) {
                    out.texels[static_cast<std::size_t>(cy) * out.width + static_cast<std::size_t>(cx)] &=
                        0xFF000000U;
                }
            }
        }
    }
    return out;
}

float pixels_per_unit(const Mat4& view_proj, float target_height_px) noexcept {
    // Row 1 of a perspective view-projection is P11 times the camera's unit up vector, so its length is P11.
    const auto& r = view_proj.m[1];
    const float p11 = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    return p11 * 0.5f * target_height_px;
}

ForestRange forest_range(float pixels_per_unit_at_1, float range_scale) noexcept {
    const float scale = std::max(range_scale, 0.0f);
    const float tree_px =
        kTreeHeightTexels * std::max(pixels_per_unit_at_1, 0.0f);  // on-screen height times distance
    ForestRange r;
    r.end = tree_px / kTreeFadePixels * scale;
    r.fade = 0.7f * r.end;
    r.lod = std::min(tree_px / kTreeLodPixels * scale, r.fade);
    return r;
}

void select_forest_tiles(const TerrainGeometry& geometry,
                         Vec3 eye,
                         const Frustum& frustum,
                         float max_distance,
                         std::vector<ForestTile>& out) {
    out.clear();
    if (!(max_distance > 0.0f) || geometry.width <= 0.0f || geometry.height <= 0.0f) {
        return;
    }
    const float t = kForestTileTexels;
    const int tiles_x = static_cast<int>(std::ceil(geometry.width / t));
    const int tiles_y = static_cast<int>(std::ceil(geometry.height / t));
    const int x0 = std::max(static_cast<int>(std::floor((eye.x - max_distance) / t)), 0);
    const int x1 = std::min(static_cast<int>(std::floor((eye.x + max_distance) / t)), tiles_x - 1);
    const int y0 = std::max(static_cast<int>(std::floor((eye.y - max_distance) / t)), 0);
    const int y1 = std::min(static_cast<int>(std::floor((eye.y + max_distance) / t)), tiles_y - 1);
    std::vector<std::tuple<float, int, int>> found;
    for (int ty = y0; ty <= y1; ++ty) {
        for (int tx = x0; tx <= x1; ++tx) {
            const Vec3 lo{static_cast<float>(tx) * t, static_cast<float>(ty) * t, 0.0f};
            const Vec3 hi{
                std::min(lo.x + t, geometry.width), std::min(lo.y + t, geometry.height), geometry.relief};
            const float dx = std::max({lo.x - eye.x, 0.0f, eye.x - hi.x});
            const float dy = std::max({lo.y - eye.y, 0.0f, eye.y - hi.y});
            const float dz = std::max({lo.z - eye.z, 0.0f, eye.z - hi.z});
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d <= max_distance && frustum.intersects_aabb(lo, hi)) {
                found.emplace_back(d, ty, tx);
            }
        }
    }
    std::sort(found.begin(), found.end());
    if (found.size() > kMaxForestTiles) {
        found.resize(kMaxForestTiles);
    }
    out.reserve(found.size());
    for (const auto& [d, ty, tx] : found) {
        out.push_back({tx, ty});
    }
}

}  // namespace pat::engine
