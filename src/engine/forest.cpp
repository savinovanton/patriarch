#include "pat/engine/forest.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>

namespace pat::engine {

namespace {

constexpr float kPi = 3.14159265f;

/// Builds one mesh into the shared buffers; indices are relative to the mesh's first vertex.
class MeshBuilder {
public:
    explicit MeshBuilder(TreeMeshes& out) : out_(out), base_(static_cast<std::int32_t>(out.vertices.size())) {
        first_index_ = static_cast<std::uint32_t>(out.indices.size());
    }

    [[nodiscard]] TreeMeshRange finish() const {
        return {first_index_, static_cast<std::uint32_t>(out_.indices.size()) - first_index_, base_};
    }

    std::uint16_t vertex(Vec3 p, Vec3 n, float crown, float shade) {
        const Vec3 u = normalize(n);
        out_.vertices.push_back({p.x, p.y, p.z, u.x, u.y, u.z, crown, shade});
        return static_cast<std::uint16_t>(out_.vertices.size() - 1U - static_cast<std::size_t>(base_));
    }

    void triangle(std::uint16_t a, std::uint16_t b, std::uint16_t c) {
        out_.indices.insert(out_.indices.end(), {a, b, c});
    }

    /// A ring of `sides` vertices at height z; the normal of each comes from `normal(angle)`.
    template <typename NormalFn>
    std::uint16_t ring(int sides, float z, float r, float turn, float crown, float shade, NormalFn normal) {
        std::uint16_t first = 0;
        for (int i = 0; i < sides; ++i) {
            const float a = turn + 2.0f * kPi * static_cast<float>(i) / static_cast<float>(sides);
            const std::uint16_t v = vertex({std::cos(a) * r, std::sin(a) * r, z}, normal(a), crown, shade);
            if (i == 0) {
                first = v;
            }
        }
        return first;
    }

    /// Side of a cone (one tier of a spruce): a ring at z0 and the apex at z1, no base.
    void cone(int sides, float z0, float r0, float z1, float turn, float shade0) {
        const float h = z1 - z0;
        const std::uint16_t ring0 = ring(sides, z0, r0, turn, 1.0f, shade0, [h, r0](float a) {
            return Vec3{std::cos(a) * h, std::sin(a) * h, r0};
        });
        const std::uint16_t apex = vertex({0.0f, 0.0f, z1}, {0.0f, 0.0f, 1.0f}, 1.0f, 1.0f);
        for (int i = 0; i < sides; ++i) {
            triangle(static_cast<std::uint16_t>(ring0 + i),
                     static_cast<std::uint16_t>(ring0 + (i + 1) % sides),
                     apex);
        }
    }

    /// A closed crown: a bottom point, rings (z, radius) and a top point; normals of the ellipsoid through
    /// them.
    void
    blob(int sides, float z_bottom, std::span<const std::pair<float, float>> rings, float z_top, float turn) {
        const float zc = 0.5f * (z_bottom + z_top);
        const float rz = 0.5f * (z_top - z_bottom);
        float rx = 0.0f;
        for (const auto& [z, r] : rings) {
            rx = std::max(rx, r);
        }
        const auto shade_at = [z_bottom, z_top](float z) {
            return 0.55f + 0.45f * (z - z_bottom) / (z_top - z_bottom);
        };
        const std::uint16_t bottom = vertex({0.0f, 0.0f, z_bottom}, {0.0f, 0.0f, -1.0f}, 1.0f, 0.5f);
        std::vector<std::uint16_t> firsts;
        for (const auto& [z, r] : rings) {
            const float dz = (z - zc) / (rz * rz);
            firsts.push_back(ring(sides, z, r, turn, 1.0f, shade_at(z), [r, rx, dz](float a) {
                return Vec3{std::cos(a) * r / (rx * rx), std::sin(a) * r / (rx * rx), dz};
            }));
        }
        const std::uint16_t top = vertex({0.0f, 0.0f, z_top}, {0.0f, 0.0f, 1.0f}, 1.0f, 1.0f);
        const auto at = [sides](std::uint16_t first, int i) {
            return static_cast<std::uint16_t>(first + i % sides);
        };
        for (int i = 0; i < sides; ++i) {
            triangle(bottom, at(firsts.front(), i + 1), at(firsts.front(), i));
            for (std::size_t k = 0; k + 1 < firsts.size(); ++k) {
                triangle(at(firsts[k], i), at(firsts[k], i + 1), at(firsts[k + 1], i));
                triangle(at(firsts[k], i + 1), at(firsts[k + 1], i + 1), at(firsts[k + 1], i));
            }
            triangle(at(firsts.back(), i), at(firsts.back(), i + 1), top);
        }
    }

    /// An open square trunk from the ground to z1.
    void trunk(float r, float z1) {
        const auto radial = [](float a) { return Vec3{std::cos(a), std::sin(a), 0.0f}; };
        const std::uint16_t low = ring(4, -0.05f, r, 0.25f * kPi, 0.0f, 0.6f, radial);
        const std::uint16_t high = ring(4, z1, r * 0.8f, 0.25f * kPi, 0.0f, 0.9f, radial);
        for (int i = 0; i < 4; ++i) {
            const auto a = static_cast<std::uint16_t>(low + i);
            const auto b = static_cast<std::uint16_t>(low + (i + 1) % 4);
            const auto c = static_cast<std::uint16_t>(high + i);
            const auto d = static_cast<std::uint16_t>(high + (i + 1) % 4);
            triangle(a, b, c);
            triangle(b, d, c);
        }
    }

private:
    TreeMeshes& out_;
    std::int32_t base_ = 0;
    std::uint32_t first_index_ = 0;
};

std::size_t mesh_index(TreeKind kind, std::size_t lod) {
    return static_cast<std::size_t>(kind) * kTreeLodCount + lod;
}

}  // namespace

TreeMeshes build_tree_meshes() {
    TreeMeshes out;
    {  // Spruce: a short trunk and three narrowing tiers, each turned a little against the one below.
        MeshBuilder b(out);
        b.trunk(0.045f, 0.25f);
        b.cone(6, 0.14f, 0.34f, 0.56f, 0.0f, 0.55f);
        b.cone(6, 0.40f, 0.26f, 0.80f, 0.52f, 0.65f);
        b.cone(6, 0.63f, 0.16f, 1.00f, 1.05f, 0.75f);
        out.meshes[mesh_index(TreeKind::Spruce, 0)] = b.finish();
    }
    {
        MeshBuilder b(out);
        b.cone(5, 0.10f, 0.32f, 1.00f, 0.0f, 0.6f);
        out.meshes[mesh_index(TreeKind::Spruce, 1)] = b.finish();
    }
    {  // Pine: a tall bare trunk and a round crown of two clumps.
        MeshBuilder b(out);
        b.trunk(0.04f, 0.62f);
        const std::pair<float, float> low[] = {{0.56f, 0.25f}, {0.70f, 0.23f}};
        b.blob(6, 0.46f, low, 0.82f, 0.0f);
        const std::pair<float, float> high[] = {{0.82f, 0.18f}};
        b.blob(6, 0.70f, high, 1.00f, 0.5f);
        out.meshes[mesh_index(TreeKind::Pine, 0)] = b.finish();
    }
    {
        MeshBuilder b(out);
        const std::pair<float, float> crown[] = {{0.74f, 0.26f}};
        b.blob(5, 0.45f, crown, 1.00f, 0.0f);
        out.meshes[mesh_index(TreeKind::Pine, 1)] = b.finish();
    }
    {  // Birch: a thin white trunk and a loose oval crown.
        MeshBuilder b(out);
        b.trunk(0.032f, 0.55f);
        const std::pair<float, float> crown[] = {{0.50f, 0.25f}, {0.76f, 0.23f}};
        b.blob(6, 0.30f, crown, 1.00f, 0.3f);
        out.meshes[mesh_index(TreeKind::Birch, 0)] = b.finish();
    }
    {
        MeshBuilder b(out);
        const std::pair<float, float> crown[] = {{0.62f, 0.26f}};
        b.blob(5, 0.30f, crown, 1.00f, 0.0f);
        out.meshes[mesh_index(TreeKind::Birch, 1)] = b.finish();
    }
    return out;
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
