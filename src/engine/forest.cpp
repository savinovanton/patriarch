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

// Orient the existing model primitives along a branch. Inverse scaling keeps normals unit length
// on long, thin foliage sprays as well as broad, flattened pine fans.
void orient_branch(std::vector<TreeVertex>& vertices,
                   std::size_t first,
                   Vec3 root,
                   Vec3 tip,
                   float width,
                   float depth,
                   float bend) {
    const Vec3 axis = normalize(tip - root);
    const Vec3 side = normalize(cross(axis, std::abs(axis.z) < 0.95f ? Vec3{0, 0, 1} : Vec3{0, 1, 0}));
    const Vec3 up = cross(side, axis);
    const float length = std::sqrt(dot(tip - root, tip - root));
    for (std::size_t i = first; i < vertices.size(); ++i) {
        TreeVertex& v = vertices[i];
        const float bow = bend * 4.0f * v.z * (1.0f - v.z);
        const Vec3 p = root + axis * (v.z * length) + side * (v.x * width + bow) + up * (v.y * depth);
        const Vec3 n =
            normalize(side * (v.nx / width) + up * (v.ny / depth) +
                      axis * (v.nz / length - v.nx * bend * 4.0f * (1.0f - 2.0f * v.z) / (width * length)));
        v.x = p.x;
        v.y = p.y;
        v.z = p.z;
        v.nx = n.x;
        v.ny = n.y;
        v.nz = n.z;
    }
}

void foliage_spray(ModelMeshBuilder& b,
                   std::vector<TreeVertex>& vertices,
                   core::Pcg32& rng,
                   Vec3 root,
                   Vec3 tip,
                   float width,
                   float depth,
                   float turn,
                   int sides = 4) {
    const std::size_t first = vertices.size();
    const std::pair<float, float> rings[] = {{0.22f, 0.94f}, {0.64f, 1.0f}};
    b.blob(sides, 0.0f, rings, 1.0f, turn);
    // Unequal branchlets break the regular diamond outline without adding triangles.
    for (std::size_t i = first; i < vertices.size(); ++i) {
        TreeVertex& v = vertices[i];
        const float jitter = static_cast<float>(rng.next_u32() >> 16U) * (1.0f / 65536.0f);
        const float sx = 0.90f + 0.10f * jitter;
        const float sy = 0.88f + 0.12f * jitter;
        v.x *= sx;
        v.y *= sy;
        v.nx /= sx;
        v.ny /= sy;
        v.shade *= 0.80f + 0.20f * jitter;
    }
    orient_branch(vertices, first, root, tip, width, depth, width * 0.12f);
}

void woody_branch(ModelMeshBuilder& b, std::vector<TreeVertex>& vertices, Vec3 root, Vec3 tip, float radius) {
    const std::size_t first = vertices.size();
    b.cone(4, 0.0f, 1.0f, 1.0f, 0.0f, 0.65f, 0.0f);
    orient_branch(vertices, first, root, tip, radius, radius, 0.0f);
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
    {  // Close spruce: overlapping boughs around a dense core, with a ragged tapering edge.
        ModelMeshBuilder b(out.vertices, out.indices);
        core::Pcg32 rng(1018, 1);
        b.trunk(0.034f, 0.93f);
        // The inner foliage joins the whorls; only their unequal tips form the silhouette.
        b.cone(6, 0.17f, 0.165f, 0.95f, 0.3f, 0.56f);
        for (int tier = 0; tier < 6; ++tier) {
            const float t = static_cast<float>(tier);
            for (int branch = 0; branch < 4; ++branch) {
                const float a = t * 1.37f + static_cast<float>(branch) * 1.5708f;
                const float r = (0.32f - t * 0.043f) * (branch == 1 ? 0.86f : 1.0f);
                const float z = 0.24f + t * 0.115f;
                const Vec3 root{-0.05f * std::cos(a), -0.05f * std::sin(a), z + 0.055f};
                const Vec3 tip{r * std::cos(a), r * std::sin(a), z - 0.055f};
                foliage_spray(b, out.vertices, rng, root, tip, r * 0.75f, 0.085f - t * 0.008f, a, 3);
            }
        }
        b.cone(6, 0.84f, 0.065f, 1.0f, 0.3f, 0.66f);
        out.meshes[kTreeMeshCount + static_cast<std::size_t>(TreeKind::Spruce)] = b.finish();
    }
    {  // Close pine: a connected, broad crown with overlapping irregular needle fans.
        ModelMeshBuilder b(out.vertices, out.indices);
        core::Pcg32 rng(1018, 2);
        b.trunk(0.033f, 0.72f);
        for (int branch = 0; branch < 10; ++branch) {
            const float t = static_cast<float>(branch);
            const float a = t * 2.4f;
            const float z = 0.35f + t * 0.040f;
            const float r = 0.27f - t * 0.009f;
            const Vec3 root{0.0f, 0.0f, z};
            const Vec3 fork{r * 0.57f * std::cos(a), r * 0.57f * std::sin(a), z + 0.045f};
            const Vec3 tip{r * std::cos(a), r * std::sin(a), z + 0.17f};
            woody_branch(b, out.vertices, root, fork, 0.009f);
            const Vec3 foliage_root{-0.035f * std::cos(a), -0.035f * std::sin(a), z + 0.02f};
            foliage_spray(b, out.vertices, rng, foliage_root, tip, 0.15f, 0.095f, a);
        }
        // A substantial inner crown hides the branch roots and connects the upper fans.
        foliage_spray(b, out.vertices, rng, {0.0f, 0.0f, 0.36f}, {0.025f, 0.01f, 1.0f}, 0.18f, 0.16f, 0.2f);
        out.meshes[kTreeMeshCount + static_cast<std::size_t>(TreeKind::Pine)] = b.finish();
    }
    {  // Close birch: a full rising crown with overlapping sides and a leafy upper core.
        ModelMeshBuilder b(out.vertices, out.indices);
        core::Pcg32 rng(1018, 3);
        b.trunk(0.026f, 0.72f);
        for (int branch = 0; branch < 12; ++branch) {
            const float t = static_cast<float>(branch);
            const float a = t * 2.4f + 0.6f;
            const float z = 0.25f + t * 0.036f;
            const float r = 0.24f - t * 0.006f;
            const Vec3 root{0.0f, 0.0f, z};
            const Vec3 fork{r * 0.55f * std::cos(a), r * 0.55f * std::sin(a), z + 0.10f};
            const Vec3 tip{r * std::cos(a), r * std::sin(a), z + 0.25f};
            woody_branch(b, out.vertices, root, fork, 0.006f);
            const Vec3 foliage_root{-0.025f * std::cos(a), -0.025f * std::sin(a), z + 0.025f};
            foliage_spray(b, out.vertices, rng, foliage_root, tip, 0.12f, 0.10f, a);
        }
        foliage_spray(b, out.vertices, rng, {0.0f, 0.0f, 0.32f}, {-0.03f, 0.015f, 1.0f}, 0.18f, 0.16f, 0.4f);
        out.meshes[kTreeMeshCount + static_cast<std::size_t>(TreeKind::Birch)] = b.finish();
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

ForestRange forest_range(float pixels_per_unit_at_1, float range_scale, bool locked) noexcept {
    const float scale = std::max(range_scale, 0.0f);
    const float tree_px =
        kTreeHeightTexels * std::max(pixels_per_unit_at_1, 0.0f);  // on-screen height times distance
    ForestRange r;
    r.end = std::min(tree_px / kTreeFadePixels * scale, kForestMaxRange);
    r.fade = 0.7f * r.end;
    r.lod = std::min(tree_px / kTreeLodPixels * scale, locked ? r.fade : std::min(r.fade, kForestMaxLod));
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
            // The distance is to possible roots. Visibility also needs the wind-swept crowns and shadows.
            constexpr float kMaxHeight = kTreeHeightTexels * (1.0f + kTreeHeightVariation);
            constexpr Vec3 canopy_bounds{kMaxHeight, kMaxHeight, kMaxHeight};
            if (d <= max_distance && frustum.intersects_aabb(lo - canopy_bounds, hi + canopy_bounds)) {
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
