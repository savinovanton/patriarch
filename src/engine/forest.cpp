#include "pat/engine/forest.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace pat::engine {

namespace {

float forest_sample(core::Pcg32& rng) {
    return static_cast<float>(rng.next_u32() >> 16U) * (1.0f / 65536.0f);
}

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
        const float jitter = forest_sample(rng);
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

std::vector<std::uint32_t> build_woodland_texture() {
    // At county scale a real trunk is subpixel. Stamp small stands into a toroidal height
    // field. Its two profiles share the same trees, so mixed woodland cannot double in
    // density on the boundary between two vegetation cells.
    constexpr int size = kWoodlandTextureSize;
    std::vector<std::uint32_t> texels(static_cast<std::size_t>(size * size));
    core::Pcg32 rng(935, 137);
    const auto unit = [&rng] { return forest_sample(rng); };
    const auto stamp = [&](float cx, float cy, float scale, float lean, float height) {
        const float width = 8.0f * scale;
        const float depth = 11.0f * scale;
        const auto left = static_cast<int>(std::floor(cx - 1.3f * width));
        const auto right = static_cast<int>(std::ceil(cx + 1.3f * width));
        const auto top = static_cast<int>(std::floor(cy - depth));
        const auto bottom = static_cast<int>(std::ceil(cy + depth));
        for (int y = top; y < bottom; ++y) {
            const float dy = (static_cast<float>(y) + 0.5f - cy) / depth;
            const float t = (dy + 1.0f) * 0.5f;
            if (t <= 0.0f || t >= 1.0f) {
                continue;
            }
            for (int x = left; x < right; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f - cx) / width + lean * dy;
                auto& texel =
                    texels[static_cast<std::size_t>(((y + size) % size) * size + (x + size) % size)];
                const auto raise = [&](unsigned shift, float z) {
                    const auto h = static_cast<std::uint32_t>(std::lround(255.0f * height * z));
                    if (h > ((texel >> shift) & 255U)) {
                        texel = (texel & ~(255U << shift)) | (h << shift) | (255U << (shift + 16U));
                    }
                };
                // Spruce in three tapering skirts. The raised central spine catches the light.
                const float ax = std::abs(dx);
                const float fir = std::max({std::min(t * 1.02f - ax, (0.50f - t) * 3.0f),
                                            std::min(t * 1.12f - 0.10f - ax, (0.72f - t) * 3.0f),
                                            std::min(t * 1.08f - 0.17f - ax, (0.91f - t) * 3.0f)});
                if (fir > 0.0f) {
                    raise(0U, 0.18f + 0.42f * (1.0f - t) + 0.40f * std::min(1.0f, fir * 2.0f));
                }
                // A broad crown with a higher centre and two uneven leafy sprays.
                const auto dome = [&](float x0, float y0, float radius) {
                    const float u = (dx - x0) / radius;
                    const float v = (dy - y0) / (radius * 0.85f);
                    return 1.0f - u * u - v * v;
                };
                const float leaves = std::max({dome(0.0f, -0.22f, 0.76f),
                                               0.85f * dome(-0.45f, 0.12f, 0.58f),
                                               0.78f * dome(0.37f, 0.22f, 0.64f)});
                if (leaves > 0.0f) {
                    raise(8U, 0.24f + 0.76f * leaves);
                }
            }
        }
    };
    // Small families of trees and open ground between them. No rows tied to a grid.
    for (int group = 0; group < 224; ++group) {
        const float x = unit() * size;
        const float y = unit() * size;
        const float angle = 6.2831853f * unit();
        const int count = 3 + static_cast<int>(rng.bounded(5U));
        for (int tree = 0; tree < count; ++tree) {
            const float a = angle + static_cast<float>(tree) * 2.39996f + 0.48f * unit();
            const float r = (9.0f + 6.0f * unit()) * std::sqrt(static_cast<float>(tree));
            const float scale = 0.64f + 0.56f * unit();
            const float lean = 0.33f * (unit() - 0.5f);
            stamp(x + r * std::cos(a), y + r * std::sin(a), scale, lean, 0.67f + 0.33f * unit());
        }
    }
    return texels;
}

std::vector<std::uint32_t> build_canopy_texture() {
    // The highest of several overlapping, unevenly spaced crowns gives the texture its ridges and gaps.
    // Wrap the crown grid and the finite differences to keep both height and slope continuous.
    constexpr int kSize = kCanopyTextureSize;
    const auto at = [](auto& field, int x, int y) -> decltype(auto) {
        return field[static_cast<std::size_t>(((y + kSize) % kSize) * kSize + (x + kSize) % kSize)];
    };
    // Stamp overlapping branches into a periodic height field. A detached spray, a slender
    // conifer and a broad hardwood must not all read as the same circular highlight from above.
    const auto crowns = [&](int count, std::uint64_t stream, bool grove) {
        const float spacing = static_cast<float>(kSize) / static_cast<float>(count);
        core::Pcg32 rng(935, stream);
        const auto unit = [&rng] { return forest_sample(rng); };
        std::vector<float> field(static_cast<std::size_t>(kSize * kSize));
        const auto stamp = [&](float cx, float cy, float rx, float ry, float angle, float height) {
            const float cs = std::cos(angle), sn = std::sin(angle);
            const float radius = std::max(rx, ry);
            const auto left = static_cast<int>(std::floor(cx - radius));
            const auto top = static_cast<int>(std::floor(cy - radius));
            const auto right = static_cast<int>(std::ceil(cx + radius));
            const auto bottom = static_cast<int>(std::ceil(cy + radius));
            for (int y = top; y < bottom; ++y) {
                for (int x = left; x < right; ++x) {
                    const float dx = static_cast<float>(x) + 0.5f - cx;
                    const float dy = static_cast<float>(y) + 0.5f - cy;
                    const float u = (dx * cs + dy * sn) / rx;
                    const float v = (dy * cs - dx * sn) / ry;
                    const float h = std::max(1.0f - u * u - v * v, 0.0f);
                    auto& z = at(field, x, y);
                    z = std::max(z, height * h * h);
                }
            }
        };
        for (int y = 0; y < count; ++y) {
            for (int x = 0; x < count; ++x) {
                const float cx = (static_cast<float>(x) + unit()) * spacing;
                const float cy = (static_cast<float>(y) + unit()) * spacing;
                const float angle = 6.2831853f * unit();
                const float radius = spacing * (grove ? 0.66f + 0.18f * unit() : 0.42f + 0.37f * unit());
                const float height = 0.46f + 0.54f * unit();
                stamp(cx, cy, radius * (1.12f + 0.46f * unit()), radius, angle, height);
                // Detached secondary tops naturally leave openings between stands. The broader
                // low-frequency layer has a bounded slope even across the edges of the tile.
                for (int lobe = 0; lobe < (grove ? 2 : 3); ++lobe) {
                    const float a = angle + static_cast<float>(lobe) * 2.0944f + unit();
                    const float offset = radius * (0.50f + 0.56f * unit());
                    const float r = radius * (grove ? 0.82f : 0.47f + 0.27f * unit());
                    const float h = height * (0.48f + 0.37f * unit());
                    stamp(cx + offset * std::cos(a), cy + offset * std::sin(a), r * 1.24f, r, a, h);
                }
            }
        }
        return field;
    };
    // Two independent streams let the low-frequency groves survive the fine crown mip handoff.
    const auto heights = crowns(16, 36, false);
    const auto groups = crowns(4, 86, true);

    const auto quantize = [](float x) {
        return static_cast<std::uint32_t>(std::lround(255.0f * std::clamp(x, 0.0f, 1.0f)));
    };
    std::vector<std::uint32_t> texels;
    texels.reserve(heights.size());
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const float dx = at(heights, x - 1, y) - at(heights, x + 1, y);
            const float dy = at(heights, x, y - 1) - at(heights, x, y + 1);
            texels.push_back(quantize(0.5f + dx) | (quantize(0.5f + dy) << 8U) |
                             (quantize(at(heights, x, y)) << 16U) | (quantize(at(groups, x, y)) << 24U));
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
