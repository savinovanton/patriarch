#include "pat/engine/settlements.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>

#include "settlement_assets.hpp"
#include "settlement_detail_assets.hpp"

namespace pat::engine {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kRiverMargin = 0.5f;
constexpr float kWatermillFoot = 0.58f;

struct SilhouetteShape {
    int merlons = 3;
    int dome_sides = 10;
    int domes = 5;
    bool tent_domes = false;
    bool tent_belfry = true;
};

float m(BuildingMaterial material) {
    return static_cast<float>(material);
}

std::size_t mesh_index(BuildingKind kind, std::size_t lod) {
    return static_cast<std::size_t>(kind) * kBuildingLodCount + lod;
}

/// A cross on top of a dome: a post from z0 to z1 and a bar.
void cross(ModelMeshBuilder& b, float z0, float z1, float half, Vec3 c = {}) {
    b.box({c.x - half, c.y - half, z0}, {c.x + half, c.y + half, z1}, m(BuildingMaterial::Gold), 1.0f);
    const float zb = z0 + 0.6f * (z1 - z0);
    b.box({c.x - half * 0.8f, c.y - half * 4.0f, zb},
          {c.x + half * 0.8f, c.y + half * 4.0f, zb + half * 2.0f},
          m(BuildingMaterial::Gold),
          1.0f);
}

/// An onion dome on a drum: the bulge `r` at `z` above the drum top `z0`, the tip at `z1`.
void onion(ModelMeshBuilder& b,
           int sides,
           float z0,
           float r,
           float z1,
           BuildingMaterial part,
           Vec3 c = {},
           bool tent = false,
           bool simple = false) {
    if (tent) {
        b.pyramid(sides, r, z0, z1, 0.0f, m(part), c);
        return;
    }
    const float h = z1 - z0;
    const std::pair<float, float> rings[] = {
        {z0 + 0.22f * h, r * 0.95f}, {z0 + 0.48f * h, r * 0.78f}, {z0 + 0.72f * h, r * 0.36f}};
    const std::span profile =
        simple ? std::span{rings}.first(1) : std::span<const std::pair<float, float>>{rings};
    b.blob(sides, z0, profile, z1, 0.0f, m(part), c);
}

/// A radial board parallel to the x-z plane, used for sails and wheel spokes.
void radial_board(ModelMeshBuilder& b,
                  Vec3 hub,
                  float angle,
                  float r0,
                  float r1,
                  float half_width,
                  BuildingMaterial material) {
    const Vec3 dir{std::cos(angle), 0.0f, std::sin(angle)};
    const Vec3 side{-dir.z * half_width, 0.0f, dir.x * half_width};
    const auto at = [&](float r, float s) { return hub + dir * r + side * s; };
    b.quad(at(r0, -1.0f),
           at(r1, -1.0f),
           at(r1, 1.0f),
           at(r0, 1.0f),
           {hub.x, hub.y - 1.0f, hub.z},
           m(material),
           0.95f);
}

/// A dark opening sits on the face of the wall, with a small offset to avoid z-fighting.
void opening(ModelMeshBuilder& b, float x, float y, float z, float half_width, float height) {
    const float face = y + std::copysign(0.004f, y);
    b.quad({x - half_width, face, z},
           {x + half_width, face, z},
           {x + half_width, face, z + height},
           {x - half_width, face, z + height},
           {x, 0.0f, z},
           m(BuildingMaterial::Ink),
           0.9f);
}

void izba(SettlementMeshes& out, BuildingKind kind) {
    const bool raised = kind == BuildingKind::RaisedIzba;
    const float half_x = raised ? 0.54f : 0.5f;
    const float half_y = raised ? 0.42f : 0.36f;
    const float eaves = raised ? 0.62f : 0.5f;
    const float ridge = raised ? 0.96f : 0.9f;
    const float floor = raised ? 0.23f : -0.3f;
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        ModelMeshBuilder b(out.vertices, out.indices);
        const bool full = lod == 0;
        if (raised) {
            b.box({-half_x, -half_y, -0.3f}, {half_x, half_y, floor}, m(BuildingMaterial::Roof), 0.66f);
        }
        b.box({-half_x, -half_y, floor}, {half_x, half_y, eaves}, m(BuildingMaterial::Log), 0.72f);
        b.gable_roof(-half_x,
                     half_x,
                     half_y,
                     eaves,
                     ridge,
                     full ? 0.08f : 0.025f,
                     m(BuildingMaterial::Roof),
                     m(BuildingMaterial::Log));
        if (full) {
            // Shared chimney coordinates keep smoke aligned in both izba variants.
            b.box({0.15f, -0.07f, 0.55f}, {0.27f, 0.07f, 1.0f}, m(BuildingMaterial::Brick), 0.9f);
            for (float side : {-half_y, half_y}) {
                for (float x : {-0.21f, 0.21f}) {
                    opening(b, x, side, eaves - 0.24f, 0.064f, 0.13f);
                }
            }
        }
        out.meshes[mesh_index(kind, lod)] = b.finish();
    }
}

void tent_church(SettlementMeshes& out, const SilhouetteShape& shape) {
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.6f, -0.6f, -0.3f}, {0.6f, 0.6f, 1.0f}, m(BuildingMaterial::Log), 0.7f);
        b.prism(8, 0.58f, 1.0f, 1.8f, kPi / 8.0f, m(BuildingMaterial::Log));
        b.pyramid(8, 0.66f, 1.8f, 3.0f, kPi / 8.0f, m(BuildingMaterial::Roof));
        b.prism(8, 0.1f, 2.95f, 3.15f, 0.0f, m(BuildingMaterial::Roof));
        onion(b, shape.dome_sides - 2, 3.12f, 0.17f, 3.55f, BuildingMaterial::Dome, {}, shape.tent_domes);
        cross(b, 3.5f, 3.75f, 0.015f);
        b.box({-1.6f, -0.45f, -0.3f}, {-0.6f, 0.45f, 0.75f}, m(BuildingMaterial::Log), 0.7f);
        b.gable_roof(
            -1.6f, -0.6f, 0.45f, 0.75f, 1.15f, 0.06f, m(BuildingMaterial::Roof), m(BuildingMaterial::Log));
        b.box({0.6f, -0.35f, -0.3f}, {1.05f, 0.35f, 0.85f}, m(BuildingMaterial::Log), 0.7f);
        b.gable_roof(
            0.6f, 1.05f, 0.35f, 0.85f, 1.15f, 0.05f, m(BuildingMaterial::Roof), m(BuildingMaterial::Log));
        out.meshes[mesh_index(BuildingKind::TentChurch, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.6f, -0.6f, -0.3f}, {0.6f, 0.6f, 1.2f}, m(BuildingMaterial::Log), 0.7f);
        b.pyramid(4, 0.85f, 1.2f, 3.05f, kPi / 4.0f, m(BuildingMaterial::Roof));
        onion(b, 5, 2.99f, 0.17f, 3.55f, BuildingMaterial::Dome, {}, shape.tent_domes, true);
        b.box({-1.5f, -0.45f, -0.3f}, {-0.6f, 0.45f, 0.9f}, m(BuildingMaterial::Log), 0.7f);
        out.meshes[mesh_index(BuildingKind::TentChurch, 1)] = b.finish();
    }
}

void church(SettlementMeshes& out, const SilhouetteShape& shape) {
    const Vec3 belfry{-2.0f, 0.0f, 0.0f};
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.9f, -0.7f, -0.3f}, {0.7f, 0.7f, 1.3f}, m(BuildingMaterial::Whitewash), 0.75f);
        b.gable_roof(-0.9f,
                     0.7f,
                     0.7f,
                     1.3f,
                     1.65f,
                     0.06f,
                     m(BuildingMaterial::GreenRoof),
                     m(BuildingMaterial::Whitewash));
        b.prism(8, 0.32f, 1.45f, 2.2f, 0.0f, m(BuildingMaterial::Whitewash));
        onion(b, shape.dome_sides, 2.15f, 0.42f, 3.05f, BuildingMaterial::Dome, {}, shape.tent_domes);
        cross(b, 3.0f, 3.3f, 0.02f);
        b.box({-1.7f, -0.5f, -0.3f}, {-0.9f, 0.5f, 0.9f}, m(BuildingMaterial::Whitewash), 0.75f);
        b.gable_roof(-1.7f,
                     -0.9f,
                     0.5f,
                     0.9f,
                     1.2f,
                     0.05f,
                     m(BuildingMaterial::GreenRoof),
                     m(BuildingMaterial::Whitewash));
        b.prism(4, 0.34f, -0.3f, 2.0f, kPi / 4.0f, m(BuildingMaterial::Whitewash), belfry);
        b.pyramid(8, 0.3f, 2.0f, 2.7f, 0.0f, m(BuildingMaterial::GreenRoof), belfry);
        out.meshes[mesh_index(BuildingKind::Church, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-1.7f, -0.6f, -0.3f}, {0.7f, 0.6f, 1.3f}, m(BuildingMaterial::Whitewash), 0.75f);
        b.gable_roof(-1.7f,
                     0.7f,
                     0.6f,
                     1.3f,
                     1.65f,
                     0.0f,
                     m(BuildingMaterial::GreenRoof),
                     m(BuildingMaterial::Whitewash));
        b.prism(5, 0.32f, 1.5f, 2.2f, 0.0f, m(BuildingMaterial::Whitewash));
        onion(b, 5, 2.15f, 0.42f, 3.05f, BuildingMaterial::Dome, {}, shape.tent_domes, true);
        b.prism(4, 0.34f, -0.3f, 2.0f, kPi / 4.0f, m(BuildingMaterial::Whitewash), belfry);
        b.pyramid(4, 0.33f, 2.0f, 2.7f, kPi / 4.0f, m(BuildingMaterial::GreenRoof), belfry);
        out.meshes[mesh_index(BuildingKind::Church, 1)] = b.finish();
    }
}

void cathedral(SettlementMeshes& out, BuildingKind kind, const SilhouetteShape& shape) {
    constexpr float kCorner = 0.7f;
    const int domes = kind == BuildingKind::TownCathedral ? std::min(3, shape.domes) : shape.domes;
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        ModelMeshBuilder b(out.vertices, out.indices);
        const bool full = lod == 0;
        b.box({-1.2f, -1.2f, -0.3f}, {1.2f, 1.2f, 1.9f}, m(BuildingMaterial::Whitewash), 0.75f);
        b.pyramid(4, 1.75f, 1.9f, 2.3f, kPi / 4.0f, m(BuildingMaterial::GreenRoof));
        b.prism(full ? 8 : 5, 0.42f, 2.0f, 3.0f, 0.0f, m(BuildingMaterial::Whitewash));
        onion(b,
              full ? shape.dome_sides : 6,
              2.95f,
              0.55f,
              4.05f,
              BuildingMaterial::Gold,
              {},
              shape.tent_domes,
              !full);
        if (full) {
            b.box({1.2f, -0.6f, -0.3f}, {1.6f, 0.6f, 1.4f}, m(BuildingMaterial::Whitewash), 0.75f);
            cross(b, 4.0f, 4.35f, 0.025f);
        }
        for (const float sx : {-kCorner, kCorner}) {
            for (const float sy : {-kCorner, kCorner}) {
                if (domes == 1 || (domes == 3 && sx != sy)) {
                    continue;
                }
                const Vec3 c{sx, sy, 0.0f};
                if (full) {
                    b.prism(8, 0.26f, 2.0f, 2.7f, 0.0f, m(BuildingMaterial::Whitewash), c);
                    onion(b,
                          shape.dome_sides - 2,
                          2.65f,
                          0.34f,
                          3.35f,
                          BuildingMaterial::Dome,
                          c,
                          shape.tent_domes);
                } else {
                    onion(b, 5, 2.15f, 0.34f, 3.35f, BuildingMaterial::Dome, c, shape.tent_domes, true);
                }
            }
        }
        out.meshes[mesh_index(kind, lod)] = b.finish();
    }
}

// Match the square base, open ringing tier and tent of the town study at map scale.
void tent_belfry(SettlementMeshes& out) {
    constexpr float kTurn = kPi / 8.0f;
    const float lime = m(BuildingMaterial::Whitewash);
    const float roof = m(BuildingMaterial::GreenRoof);
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.64f, -0.64f, -0.3f}, {0.64f, 0.64f, 1.67f}, m(BuildingMaterial::Brick));
        b.box({-0.69f, -0.69f, 1.61f}, {0.69f, 0.69f, 1.74f}, lime);
        for (float side : {-0.64f, 0.64f}) {
            opening(b, 0.0f, side, 0.78f, 0.095f, 0.41f);
        }
        b.prism(8, 0.65f, 1.74f, 2.64f, kTurn, lime);
        b.prism(8, 0.71f, 2.64f, 2.73f, kTurn, m(BuildingMaterial::Brick));
        for (float x : {-0.45f, 0.45f}) {
            for (float y : {-0.45f, 0.45f}) {
                b.box({x - 0.08f, y - 0.08f, 2.73f}, {x + 0.08f, y + 0.08f, 3.59f}, lime);
            }
        }
        b.prism(6, 0.22f, 2.91f, 3.48f, 0.0f, m(BuildingMaterial::Gold));
        b.box({-0.58f, -0.58f, 3.48f}, {0.58f, 0.58f, 3.62f}, m(BuildingMaterial::Brick));
        b.pyramid(8, 0.87f, 3.62f, 5.79f, kTurn, roof);
        cross(b, 5.58f, 6.1f, 0.031f);
        out.meshes[mesh_index(BuildingKind::BellTower, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        // The roof hides the tops. Spend those triangles on keeping the brick base at both LODs.
        for (const float side : {-0.62f, 0.62f}) {
            const auto walls_at = [&](float lo, float hi, float part) {
                const Vec3 inside{0.0f, 0.0f, (lo + hi) * 0.5f};
                b.quad({side, -0.62f, lo},
                       {side, 0.62f, lo},
                       {side, 0.62f, hi},
                       {side, -0.62f, hi},
                       inside,
                       part,
                       0.9f);
                b.quad({-0.62f, side, lo},
                       {0.62f, side, lo},
                       {0.62f, side, hi},
                       {-0.62f, side, hi},
                       inside,
                       part,
                       0.9f);
            };
            walls_at(-0.3f, 1.67f, m(BuildingMaterial::Brick));
            walls_at(1.67f, 3.62f, lime);
        }
        b.pyramid(4, 0.95f, 3.62f, 5.81f, kPi / 4.0f, roof);
        b.pyramid(4, 0.13f, 5.72f, 6.1f, 0.0f, m(BuildingMaterial::Gold));
        out.meshes[mesh_index(BuildingKind::BellTower, 1)] = b.finish();
    }
}

void bell_tower(SettlementMeshes& out, const SilhouetteShape& shape) {
    if (shape.tent_belfry) {
        tent_belfry(out);
        return;
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.prism(8, 0.65f, -0.3f, 1.6f, kPi / 8.0f, m(BuildingMaterial::Whitewash));
        b.prism(8, 0.55f, 1.6f, 3.0f, kPi / 8.0f, m(BuildingMaterial::Whitewash));
        b.prism(8, 0.45f, 3.0f, 4.2f, kPi / 8.0f, m(BuildingMaterial::Whitewash));
        b.prism(8, 0.3f, 4.2f, 4.9f, kPi / 8.0f, m(BuildingMaterial::Whitewash));
        onion(b, shape.dome_sides, 4.85f, 0.4f, 5.8f, BuildingMaterial::Gold, {}, shape.tent_domes);
        cross(b, 5.75f, 6.1f, 0.025f);
        out.meshes[mesh_index(BuildingKind::BellTower, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.prism(6, 0.6f, -0.3f, 4.9f, 0.0f, m(BuildingMaterial::Whitewash));
        b.pyramid(6, 0.4f, 4.9f, 5.8f, 0.0f, m(BuildingMaterial::Gold));
        out.meshes[mesh_index(BuildingKind::BellTower, 1)] = b.finish();
    }
}

// The generated indices stay local to each LOD, exactly like ModelMeshBuilder::finish().
ModelMeshRange append_model(SettlementMeshes& out,
                            std::span<const ModelVertex> vertices,
                            std::span<const std::uint16_t> indices) {
    const ModelMeshRange range{static_cast<std::uint32_t>(out.indices.size()),
                               static_cast<std::uint32_t>(indices.size()),
                               static_cast<std::int32_t>(out.vertices.size())};
    out.vertices.insert(out.vertices.end(), vertices.begin(), vertices.end());
    out.indices.insert(out.indices.end(), indices.begin(), indices.end());
    return range;
}

void windmill(SettlementMeshes& out) {
    using namespace settlement_assets;
    out.meshes[mesh_index(BuildingKind::Windmill, 0)] =
        append_model(out, kMillLod0Vertices, kMillLod0Indices);
    out.meshes[mesh_index(BuildingKind::Windmill, 1)] =
        append_model(out, kMillLod1Vertices, kMillLod1Indices);
}

void watermill(SettlementMeshes& out) {
    // The local +y side faces the water. Its apron bridges the gap to the wheel.
    constexpr Vec3 kHub{0.0f, 1.17f, 0.49f};
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        ModelMeshBuilder b(out.vertices, out.indices);
        const bool full = lod == 0;
        b.box({-0.53f, -0.37f, -0.3f}, {0.53f, 0.37f, 0.85f}, m(BuildingMaterial::Log));
        b.gable_roof(-0.53f,
                     0.53f,
                     0.37f,
                     0.85f,
                     1.4f,
                     full ? 0.09f : 0.02f,
                     m(BuildingMaterial::Roof),
                     m(BuildingMaterial::Log));
        const int paddles = full ? 10 : 6;
        const auto rim = [&](int i, float y, float radius) {
            const float a = static_cast<float>(i) * 2.0f * kPi / static_cast<float>(paddles);
            return kHub + Vec3{std::cos(a) * radius, y, std::sin(a) * radius};
        };
        for (int i = 0; i < paddles; ++i) {
            b.quad(rim(i, 0.0f, 0.54f),
                   rim(i + 1, 0.0f, 0.54f),
                   rim(i + 1, 0.0f, 0.43f),
                   rim(i, 0.0f, 0.43f),
                   {kHub.x, kHub.y - 1.0f, kHub.z},
                   m(BuildingMaterial::Roof),
                   0.9f);
            if (full) {
                b.quad(rim(i, -0.21f, 0.54f),
                       rim(i, 0.21f, 0.54f),
                       rim(i, 0.21f, 0.40f),
                       rim(i, -0.21f, 0.40f),
                       kHub,
                       m(BuildingMaterial::Log),
                       0.95f);
            }
        }
        for (int i = 0; i < (full ? 4 : 2); ++i) {
            radial_board(b,
                         kHub,
                         static_cast<float>(i) * kPi / (full ? 4.0f : 2.0f),
                         -0.48f,
                         0.48f,
                         0.035f,
                         BuildingMaterial::Log);
        }
        b.box({-0.08f, 0.30f, 0.41f}, {0.08f, full ? 1.40f : kHub.y, 0.57f}, m(BuildingMaterial::Log));
        if (full) {
            b.box({-0.25f, 0.31f, -0.2f}, {0.25f, 0.93f, 0.09f}, m(BuildingMaterial::Roof));
            opening(b, -0.16f, -0.37f, 0.31f, 0.08f, 0.28f);
        }
        out.meshes[mesh_index(BuildingKind::Watermill, lod)] = b.finish();
    }
}

void wood_chapel(SettlementMeshes& out, const SilhouetteShape& shape) {
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        ModelMeshBuilder b(out.vertices, out.indices);
        const bool full = lod == 0;
        b.box({-0.77f, -0.48f, -0.3f}, {0.66f, 0.48f, 0.93f}, m(BuildingMaterial::Log), 0.72f);
        b.gable_roof(-0.77f,
                     0.66f,
                     0.48f,
                     0.93f,
                     1.64f,
                     full ? 0.1f : 0.03f,
                     m(BuildingMaterial::Roof),
                     m(BuildingMaterial::Log));
        b.prism(full ? 6 : 4, 0.13f, 1.57f, 1.91f, 0.0f, m(BuildingMaterial::Roof));
        if (full) {
            onion(b, shape.dome_sides - 2, 1.88f, 0.21f, 2.23f, BuildingMaterial::Dome, {}, shape.tent_domes);
            cross(b, 2.19f, 2.4f, 0.014f);
            for (float y : {-0.48f, 0.48f}) {
                opening(b, -0.18f, y, 0.43f, 0.07f, 0.30f);
            }
        } else {
            b.pyramid(6, 0.21f, 1.9f, 2.24f, 0.0f, m(BuildingMaterial::Dome));
        }
        out.meshes[mesh_index(BuildingKind::WoodChapel, lod)] = b.finish();
    }
}

void walls(SettlementMeshes& out, const SilhouetteShape& shape) {
    {  // Brick wall: the swallowtail merlons of the Moscow Kremlin, reduced to blocks on both edges.
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.5f, -0.17f, -0.6f}, {0.5f, 0.17f, 0.7f}, m(BuildingMaterial::Brick), 0.7f);
        for (int i = 0; i < shape.merlons; ++i) {
            // Preserve the original atlas exactly for the default three merlons.
            const float x = shape.merlons == 3
                                ? (static_cast<float>(i) - 1.0f) * 0.33f
                                : (static_cast<float>(i) + 0.5f) / static_cast<float>(shape.merlons) - 0.5f;
            const float half = std::min(0.07f, 0.3f / static_cast<float>(shape.merlons));
            b.box({x - half, -0.17f, 0.7f}, {x + half, -0.08f, 0.85f}, m(BuildingMaterial::Brick), 0.95f);
            b.box({x - half, 0.08f, 0.7f}, {x + half, 0.17f, 0.85f}, m(BuildingMaterial::Brick), 0.95f);
        }
        out.meshes[mesh_index(BuildingKind::StoneWall, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.5f, -0.17f, -0.6f}, {0.5f, 0.17f, 0.78f}, m(BuildingMaterial::Brick), 0.7f);
        out.meshes[mesh_index(BuildingKind::StoneWall, 1)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.4f, -0.4f, -0.6f}, {0.4f, 0.4f, 1.3f}, m(BuildingMaterial::Brick), 0.7f);
        b.box({-0.32f, -0.32f, 1.3f}, {0.32f, 0.32f, 1.75f}, m(BuildingMaterial::Brick), 0.9f);
        b.pyramid(4, 0.5f, 1.75f, 2.55f, kPi / 4.0f, m(BuildingMaterial::GreenRoof));
        b.pyramid(4, 0.06f, 2.5f, 2.7f, kPi / 4.0f, m(BuildingMaterial::Gold));
        out.meshes[mesh_index(BuildingKind::StoneTower, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.4f, -0.4f, -0.6f}, {0.4f, 0.4f, 1.6f}, m(BuildingMaterial::Brick), 0.7f);
        b.pyramid(4, 0.55f, 1.6f, 2.55f, kPi / 4.0f, m(BuildingMaterial::GreenRoof));
        out.meshes[mesh_index(BuildingKind::StoneTower, 1)] = b.finish();
    }
    {  // Palisade: logs side by side, sharpened at the top (a ridge along the wall).
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.5f, -0.1f, -0.6f}, {0.5f, 0.1f, 0.55f}, m(BuildingMaterial::Log), 0.7f);
        b.gable_roof(
            -0.5f, 0.5f, 0.1f, 0.55f, 0.68f, 0.0f, m(BuildingMaterial::Log), m(BuildingMaterial::Log));
        out.meshes[mesh_index(BuildingKind::Palisade, 0)] = b.finish();
    }
    {
        ModelMeshBuilder b(out.vertices, out.indices);
        b.box({-0.5f, -0.1f, -0.6f}, {0.5f, 0.1f, 0.62f}, m(BuildingMaterial::Log), 0.7f);
        out.meshes[mesh_index(BuildingKind::Palisade, 1)] = b.finish();
    }
    using namespace settlement_assets;
    out.meshes[mesh_index(BuildingKind::WoodTower, 0)] =
        append_model(out, kTowerLod0Vertices, kTowerLod0Indices);
    out.meshes[mesh_index(BuildingKind::WoodTower, 1)] =
        append_model(out, kTowerLod1Vertices, kTowerLod1Indices);
}

void marker(SettlementMeshes& out) {  // A church in ink with a gold dome, one unit high.
    ModelMeshBuilder b(out.vertices, out.indices);
    b.box({-0.22f, -0.22f, 0.0f}, {0.22f, 0.22f, 0.5f}, m(BuildingMaterial::Ink), 0.9f);
    b.pyramid(4, 0.36f, 0.5f, 0.82f, kPi / 4.0f, m(BuildingMaterial::Ink));
    const std::pair<float, float> dome[] = {{0.88f, 0.09f}};
    b.blob(6, 0.8f, dome, 1.0f, 0.0f, m(BuildingMaterial::Gold));
    out.meshes[kMarkerMesh] = b.finish();
}

// ---- layout

float unit(core::Pcg32& rng) {
    return static_cast<float>(rng.next_u32() >> 8U) * (1.0f / 16777216.0f);
}

float between(core::Pcg32& rng, float lo, float hi) {
    return lo + (hi - lo) * unit(rng);
}

/// River points by cell, to keep the buildings out of the ribbons.
class RiverIndex {
public:
    static constexpr float kCell = 8.0f;

    explicit RiverIndex(std::span<const RiverVertex> rivers) : rivers_(rivers) {
        cells_.reserve(rivers.size());
        for (std::size_t i = 0; i < rivers.size(); ++i) {
            cells_.emplace_back(key(rivers[i].x, rivers[i].y), static_cast<std::uint32_t>(i));
            max_half_width_ = std::max(max_half_width_, rivers[i].half_width);
        }
        std::sort(cells_.begin(), cells_.end());
    }

    /// Calls visit for points in the intersecting cells, including half-width and bank margin.
    /// A true result from visit stops the search.
    template <class Visit>
    bool visit_near(float x, float y, float radius, Visit visit) const {
        if (cells_.empty()) {
            return false;
        }
        const float reach = radius + max_half_width_ + kRiverMargin;
        const auto min_x = static_cast<std::int64_t>(std::floor((x - reach) / kCell));
        const auto max_x = static_cast<std::int64_t>(std::floor((x + reach) / kCell));
        const auto min_y = static_cast<std::int64_t>(std::floor((y - reach) / kCell));
        const auto max_y = static_cast<std::int64_t>(std::floor((y + reach) / kCell));
        for (std::int64_t cy = min_y; cy <= max_y; ++cy) {
            for (std::int64_t cx = min_x; cx <= max_x; ++cx) {
                const std::uint64_t k = pack(cx, cy);
                auto it = std::lower_bound(
                    cells_.begin(), cells_.end(), std::pair<std::uint64_t, std::uint32_t>{k, 0});
                for (; it != cells_.end() && it->first == k; ++it) {
                    if (visit(rivers_[it->second])) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    /// True when a disc of radius around (x, y) touches a river's ribbon and its bank margin.
    [[nodiscard]] bool near(float x, float y, float radius) const {
        return visit_near(x, y, radius, [&](const RiverVertex& v) {
            const float dx = v.x - x;
            const float dy = v.y - y;
            const float r = v.half_width + kRiverMargin + radius;
            return dx * dx + dy * dy < r * r;
        });
    }

private:
    static std::uint64_t pack(std::int64_t cx, std::int64_t cy) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(cy)) << 32U) |
               static_cast<std::uint32_t>(cx);
    }
    static std::uint64_t key(float x, float y) {
        return pack(static_cast<std::int64_t>(std::floor(x / kCell)),
                    static_cast<std::int64_t>(std::floor(y / kCell)));
    }

    std::span<const RiverVertex> rivers_;
    std::vector<std::pair<std::uint64_t, std::uint32_t>> cells_;
    float max_half_width_ = 0.0f;
};

class Planner {
public:
    Planner(const mapdata::MapData& map, std::span<const RiverVertex> rivers, SettlementLayout& out)
        : map_(map), rivers_(rivers), out_(out) {}

    /// Land of the map at (x, y) (and of `province` unless it is 0).
    [[nodiscard]] bool land(float x, float y, std::uint16_t province = 0) const {
        if (!(x >= 1.0f && y >= 1.0f && x < static_cast<float>(map_.width) - 1.0f &&
              y < static_cast<float>(map_.height) - 1.0f)) {
            return false;
        }
        const std::size_t i = map_.index(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y));
        return map_.is_land(i) && (province == 0 || map_.provinces[i] == province);
    }

    /// A building can stand at (x, y) when its foot (a disc of `radius`) is on land and out of the rivers.
    [[nodiscard]] bool free(float x, float y, float radius) const {
        return land(x, y) && land(x + radius, y) && land(x - radius, y) && land(x, y + radius) &&
               land(x, y - radius) && !rivers_.near(x, y, radius);
    }

    void begin(float x, float y, std::uint16_t province, mapdata::SettlementRank rank) {
        cx_ = x;
        cy_ = y;
        province_ = province;
        rank_ = rank;
        const auto ix = static_cast<std::uint32_t>(x);
        const auto iy = static_cast<std::uint32_t>(y);
        const auto material = static_cast<mapdata::Material>(map_.materials[map_.index(ix, iy)] & 15U);
        const auto density = [&](mapdata::Vegetation kind) {
            return map_.vegetation.at(kind, ix, iy, map_.width);
        };
        wooded_ = material == mapdata::Material::Forest ||
                  (!map_.vegetation.empty() &&
                   density(mapdata::Vegetation::Conifer) + density(mapdata::Vegetation::Birch) >= 64);
        first_ = out_.sites.size();
    }

    /// Places a building at an offset (dx, dy) from the centre; false when it does not fit there.
    bool put(BuildingKind kind, float dx, float dy, float turn, float size, float length, float seed) {
        const float x = cx_ + dx;
        const float y = cy_ + dy;
        if (kind == BuildingKind::Izba) {
            const bool urban = rank_ >= mapdata::SettlementRank::Town;
            const float raised_chance = (wooded_ ? 0.72f : 0.12f) + (urban ? 0.16f : 0.0f);
            if (seed < raised_chance) {
                kind = BuildingKind::RaisedIzba;
            }
        } else if (kind == BuildingKind::TentChurch &&
                   (rank_ == mapdata::SettlementRank::Village ||
                    (!wooded_ && rank_ <= mapdata::SettlementRank::Ostrog && seed < 0.75f))) {
            kind = BuildingKind::WoodChapel;
        }
        const bool wall = kind == BuildingKind::StoneWall || kind == BuildingKind::Palisade;
        const float radius = size * (kind == BuildingKind::Watermill ? kWatermillFoot : wall ? 0.18f : 0.45f);
        if (!free(x, y, radius)) {
            return false;
        }
        BuildingSite s;
        s.x = x;
        s.y = y;
        s.turn = turn;
        s.size = size;
        s.length = length;
        s.seed = seed;
        s.kind = static_cast<float>(kind);
        s.rank = static_cast<float>(rank_);
        out_.sites.push_back(s);
        ++out_.per_kind[static_cast<std::size_t>(kind)];
        if (kind == BuildingKind::Outskirts) {
            out_.clearings.push_back({x, y, 5.2f * size + 1.0f});
        }
        return true;
    }

    /// Replaces one windmill plot when a dry bank in the same province is reachable from the settlement.
    bool watermill(core::Pcg32& rng, float r0, float r1, float size) {
        constexpr float kBankGap = kRiverMargin + 0.04f;
        const float radius = kWatermillFoot * size;
        const float preferred = 0.5f * (r0 + r1);
        float best = r1 - r0;
        BuildingSite site;
        rivers_.visit_near(cx_, cy_, r1 + radius + 0.04f, [&](const RiverVertex& v) {
            if (v.side > 0.0f || (v.tx == 0.0f && v.ty == 0.0f)) {
                return false;
            }
            const float bank_offset = v.half_width + kBankGap + radius;
            for (float side : {-1.0f, 1.0f}) {
                const float nx = -v.ty * side;
                const float ny = v.tx * side;
                const float x = v.x + nx * bank_offset;
                const float y = v.y + ny * bank_offset;
                const float distance = std::hypot(x - cx_, y - cy_);
                const float score = std::abs(distance - preferred);
                if (distance < r0 || distance > r1 || score >= best || !land(x, y, province_) ||
                    !free(x, y, radius)) {
                    continue;
                }
                const bool occupied =
                    std::any_of(watermills_.begin(), watermills_.end(), [&](const auto& mill) {
                        const float dx = mill.first - x;
                        const float dy = mill.second - y;
                        return dx * dx + dy * dy < 4.0f;
                    });
                if (!occupied) {
                    best = score;
                    site.x = x;
                    site.y = y;
                    site.turn = std::atan2(nx, -ny);
                }
            }
            return best == 0.0f;
        });
        if (best == r1 - r0) {
            return false;
        }
        if (!put(BuildingKind::Watermill, site.x - cx_, site.y - cy_, site.turn, size, 1.0f, unit(rng))) {
            return false;
        }
        watermills_.emplace_back(site.x, site.y);
        return true;
    }

    /// Seeded separately so adding decoration never changes the A11 house/hamlet plan.
    void outskirts(const mapdata::SettlementSite& site) {
        core::Pcg32 rng(site.seed, 0x4F555453U);
        const float radius = site.rank == mapdata::SettlementRank::Capital ? 18.0f
                             : site.rank == mapdata::SettlementRank::Town  ? 12.0f
                                                                           : 7.5f;
        const float start = between(rng, 0.0f, 2.0f * kPi);
        for (int plot = 0; plot < 3; ++plot) {
            const float a = start + static_cast<float>(plot) * 2.0f * kPi / 3.0f;
            const float dx = std::cos(a) * radius;
            const float dy = std::sin(a) * radius;
            const float x = cx_ + dx;
            const float y = cy_ + dy;
            // Same A9 farmland mask, with the plains fallback on maps without A7.
            if (!free(x, y, 5.2f) || !land(x, y, site.province)) {
                continue;
            }
            const auto ix = static_cast<std::uint32_t>(x);
            const auto iy = static_cast<std::uint32_t>(y);
            if (map_.vegetation.empty()
                    ? (map_.materials[map_.index(ix, iy)] & 15U) !=
                          static_cast<std::uint8_t>(mapdata::Material::Plains)
                    : map_.vegetation.at(mapdata::Vegetation::Farmland, ix, iy, map_.width) <= 20U) {
                continue;
            }
            const auto height = [&](std::uint32_t hx, std::uint32_t hy) {
                return static_cast<float>(map_.heights[map_.index(hx, hy)]);
            };
            const float gx = height(ix + 1U, iy) - height(ix - 1U, iy);
            const float gy = height(ix, iy + 1U) - height(ix, iy - 1U);
            const float turn = gx * gx + gy * gy > 1.0f ? std::atan2(gy, gx) + 0.5f * kPi : a;
            (void)put(BuildingKind::Outskirts, dx, dy, turn, 1.0f, 1.0f, unit(rng));
        }
    }

    /// Closes the settlement: its marker (none for a hamlet) and the clearing of the forest.
    void end(bool marker) {
        if (out_.sites.size() == first_) {
            return;  // nothing fitted
        }
        // Generate the whole street plan first, so resolving roof collisions never consumes more
        // random numbers or moves the next landmark. Reserve public buildings before private yards.
        const auto house = [](const BuildingSite& s) {
            return s.kind == static_cast<float>(BuildingKind::Izba) ||
                   s.kind == static_cast<float>(BuildingKind::RaisedIzba);
        };
        auto plots = std::span(out_.sites).subspan(first_);
        yards_.clear();
        for (const auto& s : plots) {
            if (!house(s)) {
                yards_.push_back({s.x, s.y, 0.68f * s.size * s.length});
            }
        }
        float tallest = 0.0f;
        float extent = 2.0f;
        std::size_t kept = 0;
        for (const auto& s : plots) {
            const auto kind = static_cast<std::size_t>(s.kind);
            if (house(s)) {
                const float radius = 0.60f * s.size * s.length;
                if (std::any_of(yards_.begin(), yards_.end(), [&](const Yard& yard) {
                        const float dx = yard.x - s.x;
                        const float dy = yard.y - s.y;
                        const float gap = radius + yard.radius;
                        return dx * dx + dy * dy < gap * gap;
                    })) {
                    --out_.per_kind[kind];
                    continue;
                }
                yards_.push_back({s.x, s.y, radius});
            }
            tallest = std::max(tallest, kBuildingHeights[kind] * s.size);
            extent = std::max(extent, std::hypot(s.x - cx_, s.y - cy_) + s.size);
            plots[kept++] = s;
        }
        out_.sites.resize(first_ + kept);
        if (marker) {
            BuildingSite s;
            s.x = cx_;
            s.y = cy_;
            s.length = tallest;
            s.kind = kMarkerKind;
            s.rank = static_cast<float>(rank_);
            out_.sites.push_back(s);
            ++out_.per_kind[kBuildingKindCount];
        }
        out_.clearings.push_back({cx_, cy_, extent + 1.0f});
    }

private:
    const mapdata::MapData& map_;
    RiverIndex rivers_;
    SettlementLayout& out_;
    float cx_ = 0.0f;
    float cy_ = 0.0f;
    std::uint16_t province_ = 0;
    mapdata::SettlementRank rank_ = mapdata::SettlementRank::Village;
    bool wooded_ = false;
    std::vector<std::pair<float, float>> watermills_;
    std::size_t first_ = 0;
    struct Yard {
        float x, y, radius;
    };
    std::vector<Yard> yards_;
};

/// Izbas along `streets` streets running out from the centre between radius r0 and r1, gable ends to the
/// street, plus a few off the streets.
void posad(Planner& p, core::Pcg32& rng, int streets, int houses, float r0, float r1, float house_size) {
    const float base = between(rng, 0.0f, 2.0f * kPi);
    int placed = 0;
    for (float r = r0; r <= r1 && placed < houses; r += 1.3f) {
        for (int s = 0; s < streets && placed < houses; ++s) {
            const float a = base + 2.0f * kPi * static_cast<float>(s) / static_cast<float>(streets) +
                            0.15f * (unit(rng) - 0.5f) + 0.04f * r;  // streets bend a little
            for (const float side : {-0.75f, 0.75f}) {
                if (placed >= houses || unit(rng) < 0.12f) {
                    continue;  // a gap: a garden or a yard
                }
                const float along = r + 0.25f * (unit(rng) - 0.5f);
                const float dx = std::cos(a) * along - std::sin(a) * side;
                const float dy = std::sin(a) * along + std::cos(a) * side;
                const float size = house_size * between(rng, 0.85f, 1.15f);
                if (p.put(BuildingKind::Izba,
                          dx,
                          dy,
                          a + 0.5f * kPi + 0.12f * (unit(rng) - 0.5f),
                          size,
                          between(rng, 1.0f, 1.3f),
                          unit(rng))) {
                    ++placed;
                }
            }
        }
    }
    // Scattered houses between the streets.
    for (int i = 0; i < houses / 5; ++i) {
        const float a = between(rng, 0.0f, 2.0f * kPi);
        const float r = between(rng, r0, r1);
        (void)p.put(BuildingKind::Izba,
                    std::cos(a) * r,
                    std::sin(a) * r,
                    between(rng, 0.0f, kPi),
                    house_size * between(rng, 0.8f, 1.1f),
                    between(rng, 1.0f, 1.3f),
                    unit(rng));
    }
}

/// A ring of walls with towers at its corners around the centre (radius r, `towers` corners).
void walls_around(Planner& p,
                  core::Pcg32& rng,
                  float r,
                  int towers,
                  float jitter,
                  BuildingKind wall,
                  BuildingKind tower,
                  float tower_size) {
    const float base = between(rng, 0.0f, 2.0f * kPi);
    std::vector<std::pair<float, float>> corners;
    for (int i = 0; i < towers; ++i) {
        const float a = base + 2.0f * kPi * static_cast<float>(i) / static_cast<float>(towers);
        const float rr = r * (1.0f + jitter * (unit(rng) - 0.5f));
        corners.emplace_back(std::cos(a) * rr, std::sin(a) * rr);
    }
    for (int i = 0; i < towers; ++i) {
        const auto [x0, y0] = corners[static_cast<std::size_t>(i)];
        const auto [x1, y1] = corners[static_cast<std::size_t>((i + 1) % towers)];
        const float len = std::hypot(x1 - x0, y1 - y0);
        const float turn = std::atan2(y1 - y0, x1 - x0);
        const int pieces = std::max(1, static_cast<int>(std::ceil(len / 1.4f)));
        const float piece = len / static_cast<float>(pieces);
        for (int k = 0; k < pieces; ++k) {
            const float t = (static_cast<float>(k) + 0.5f) / static_cast<float>(pieces);
            (void)p.put(wall, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, turn, 1.0f, piece + 0.06f, unit(rng));
        }
        (void)p.put(tower, x0, y0, turn, tower_size, 1.0f, unit(rng));
    }
}

/// A building at (r, a) from the centre.
bool put_polar(Planner& p, core::Pcg32& rng, BuildingKind kind, float r, float a, float size) {
    return p.put(
        kind, std::cos(a) * r, std::sin(a) * r, between(rng, 0.0f, 2.0f * kPi), size, 1.0f, unit(rng));
}

/// Tries a few places in an annulus for a building.
void put_somewhere(Planner& p, core::Pcg32& rng, BuildingKind kind, float r0, float r1, float size) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        if (put_polar(p, rng, kind, between(rng, r0, r1), between(rng, 0.0f, 2.0f * kPi), size)) {
            return;
        }
    }
}

void put_mill(Planner& p, core::Pcg32& rng, float r0, float r1, float size) {
    if (!p.watermill(rng, r0, r1, size)) {
        put_somewhere(p, rng, BuildingKind::Windmill, r0, r1, size);
    }
}

void lay_out(Planner& p, core::Pcg32& rng, mapdata::SettlementRank rank) {
    using mapdata::SettlementRank;
    switch (rank) {
        case SettlementRank::Capital: {
            walls_around(p, rng, 3.6f, 8, 0.25f, BuildingKind::StoneWall, BuildingKind::StoneTower, 1.0f);
            const float a = between(rng, 0.0f, 2.0f * kPi);
            const auto inside = [&](BuildingKind kind, float r, float da, float size) {
                (void)p.put(kind, std::cos(a + da) * r, std::sin(a + da) * r, a, size, 1.0f, unit(rng));
            };
            inside(BuildingKind::Cathedral, 0.4f, 0.0f, 1.0f);
            inside(BuildingKind::BellTower, 1.9f, 1.4f, 1.0f);
            inside(BuildingKind::Cathedral, 1.9f, -1.3f, 0.8f);
            inside(BuildingKind::Church, 2.0f, 3.0f, 0.8f);
            posad(p, rng, 10, 70, 4.8f, 12.0f, 1.0f);
            for (int i = 0; i < 8; ++i) {
                put_somewhere(p, rng, BuildingKind::Church, 5.0f, 11.5f, between(rng, 0.8f, 1.0f));
            }
            for (int i = 0; i < 4; ++i) {
                put_somewhere(p, rng, BuildingKind::TentChurch, 6.0f, 12.0f, 0.85f);
            }
            walls_around(p, rng, 13.5f, 12, 0.12f, BuildingKind::Palisade, BuildingKind::WoodTower, 1.0f);
            put_mill(p, rng, 14.5f, 17.0f, 1.0f);
            for (int i = 0; i < 3; ++i) {
                put_somewhere(p, rng, BuildingKind::Windmill, 14.5f, 17.0f, 1.0f);
            }
            break;
        }
        case SettlementRank::Town: {
            walls_around(p, rng, 2.2f, 6, 0.25f, BuildingKind::Palisade, BuildingKind::WoodTower, 0.9f);
            (void)p.put(
                BuildingKind::TownCathedral, 0.0f, 0.0f, between(rng, 0.0f, kPi), 0.75f, 1.0f, unit(rng));
            put_somewhere(p, rng, BuildingKind::BellTower, 1.2f, 1.5f, 0.55f);
            posad(p, rng, 6, 22, 3.1f, 6.8f, 1.0f);
            put_somewhere(p, rng, BuildingKind::Church, 3.5f, 6.0f, 0.8f);
            put_somewhere(p, rng, BuildingKind::TentChurch, 3.5f, 6.5f, 0.75f);
            put_mill(p, rng, 7.2f, 8.8f, 1.0f);
            put_somewhere(p, rng, BuildingKind::Windmill, 7.2f, 8.8f, 1.0f);
            break;
        }
        case SettlementRank::Ostrog: {
            walls_around(p, rng, 1.85f, 4, 0.0f, BuildingKind::Palisade, BuildingKind::WoodTower, 0.85f);
            (void)p.put(BuildingKind::TentChurch, 0.0f, 0.0f, between(rng, 0.0f, kPi), 0.6f, 1.0f, unit(rng));
            posad(p, rng, 3, 6, 2.8f, 4.8f, 0.95f);
            break;
        }
        case SettlementRank::Sloboda: {
            (void)p.put(BuildingKind::TentChurch, 0.0f, 0.0f, between(rng, 0.0f, kPi), 0.8f, 1.0f, unit(rng));
            posad(p, rng, 3 + static_cast<int>(rng.bounded(2)), 11, 1.6f, 4.8f, 0.95f);
            put_mill(p, rng, 5.0f, 6.0f, 0.95f);
            break;
        }
        case SettlementRank::Village:
        case SettlementRank::Count: {
            posad(p, rng, 2, 4 + static_cast<int>(rng.bounded(4)), 0.6f, 2.8f, 0.9f);
            if (unit(rng) < 0.3f) {
                put_mill(p, rng, 3.0f, 3.8f, 0.9f);
            }
            if (unit(rng) < 0.15f) {
                put_somewhere(p, rng, BuildingKind::TentChurch, 1.0f, 2.0f, 0.55f);
            }
            break;
        }
    }
}

/// One bounded atlas entry: long strips and the garden at the edge of a field.
void outskirts_mesh(SettlementMeshes& out) {
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        ModelMeshBuilder b(out.vertices, out.indices);
        const int strips = lod == 0 ? 6 : 3;
        for (int i = 0; i < strips; ++i) {
            const float y = -2.0f + 4.0f * static_cast<float>(i) / static_cast<float>(strips);
            const float end = y + 4.0f / static_cast<float>(strips) - 0.12f;
            b.quad({-4.0f, y, 0.03f},
                   {4.0f, y, 0.03f},
                   {4.0f, end, 0.03f},
                   {-4.0f, end, 0.03f},
                   {0.0f, 0.0f, -1.0f},
                   m(BuildingMaterial::Field),
                   0.86f + 0.02f * static_cast<float>(i));
        }
        // Split rails with posts, no fortress silhouette.
        b.box({-4.0f, 2.2f, 0.22f}, {4.0f, 2.28f, 0.32f}, m(BuildingMaterial::Fence));
        const int posts = lod == 0 ? 5 : 2;
        for (int i = 0; i < posts; ++i) {
            const float x = -4.0f + 8.0f * static_cast<float>(i) / static_cast<float>(posts - 1);
            b.box({x - 0.05f, 2.18f, -0.15f}, {x + 0.05f, 2.30f, 0.55f}, m(BuildingMaterial::Fence));
        }
        b.cone(lod == 0 ? 8 : 4, 0.0f, 0.65f, 1.4f, 0.0f, 0.8f, m(BuildingMaterial::Hay));
        // Garden trees sit beside the cropped strips, leaving the haystack a yard.
        const int trees = lod == 0 ? 3 : 2;
        for (int i = 0; i < trees; ++i) {
            const Vec3 c{-3.0f + 3.0f * static_cast<float>(i), 3.0f, 0.0f};
            b.prism(4, 0.06f, -0.1f, 0.7f, 0.0f, m(BuildingMaterial::Fence), c);
            const std::pair<float, float> rings[] = {{0.65f, 0.5f}, {1.0f, 0.55f}};
            b.blob(lod == 0 ? 6 : 4, 0.4f, rings, 1.35f, 0.0f, m(BuildingMaterial::Orchard), c);
        }
        out.meshes[mesh_index(BuildingKind::Outskirts, lod)] = b.finish();
    }
}

/// Hamlets around a settlement of this rank, and how far out they lie.
struct HamletPlan {
    int count = 0;
    float r0 = 0.0f;
    float r1 = 0.0f;
};

HamletPlan hamlets_of(mapdata::SettlementRank rank) {
    using mapdata::SettlementRank;
    switch (rank) {
        case SettlementRank::Capital:
            return {10, 17.0f, 34.0f};
        case SettlementRank::Town:
            return {4, 9.0f, 24.0f};
        case SettlementRank::Ostrog:
            return {1, 7.0f, 16.0f};
        case SettlementRank::Sloboda:
            return {2, 8.0f, 20.0f};
        default:
            return {};
    }
}

}  // namespace

namespace {

SettlementMeshes build_meshes(const SilhouetteShape& shape) {
    SettlementMeshes out;
    izba(out, BuildingKind::Izba);
    tent_church(out, shape);
    church(out, shape);
    cathedral(out, BuildingKind::Cathedral, shape);
    bell_tower(out, shape);
    windmill(out);
    walls(out, shape);
    outskirts_mesh(out);
    watermill(out);
    izba(out, BuildingKind::RaisedIzba);
    wood_chapel(out, shape);
    cathedral(out, BuildingKind::TownCathedral, shape);
    marker(out);
    return out;
}

float bounded_scale(float value) {
    return std::isfinite(value) ? std::clamp(value, 0.65f, 1.0f) : 1.0f;
}

}  // namespace

namespace {

struct DetailSource {
    BuildingKind kind;
    float min_pixels;
    std::span<const ModelVertex> vertices;
    std::span<const std::uint16_t> indices;
};

// For a tall spire the facade is only a fraction of the projected height. Switch later than for houses.
using namespace settlement_assets;
constexpr DetailSource kDetailSources[] = {
    {BuildingKind::Izba, 20.0f, kDetailIzbaVertices, kDetailIzbaIndices},
    {BuildingKind::TentChurch, 40.0f, kDetailTentChurchVertices, kDetailTentChurchIndices},
    {BuildingKind::Cathedral, 48.0f, kDetailCathedralVertices, kDetailCathedralIndices},
    {BuildingKind::BellTower, 56.0f, kDetailBellTowerVertices, kDetailBellTowerIndices},
    {BuildingKind::Windmill, 26.0f, kDetailWindmillVertices, kDetailWindmillIndices},
    {BuildingKind::WoodTower, 28.0f, kDetailWoodTowerVertices, kDetailWoodTowerIndices},
    {BuildingKind::RaisedIzba, 20.0f, kDetailRaisedIzbaVertices, kDetailRaisedIzbaIndices},
    {BuildingKind::Church, 38.0f, kDetailChurchVertices, kDetailChurchIndices},
    {BuildingKind::TownCathedral, 48.0f, kDetailTownCathedralVertices, kDetailTownCathedralIndices},
};
static_assert(kSettlementMeshCount + std::size(kDetailSources) == kSettlementDrawCount);

}  // namespace

BuildingDetail building_detail(BuildingKind kind) noexcept {
    for (std::size_t i = 0; i < std::size(kDetailSources); ++i) {
        if (kDetailSources[i].kind == kind) {
            return {kSettlementMeshCount + i, kDetailSources[i].min_pixels};
        }
    }
    return {};
}

SettlementMeshes build_settlement_meshes(bool include_detail) {
    SettlementMeshes out = build_meshes({});
    if (include_detail) {
        for (const auto& source : kDetailSources) {
            out.meshes.push_back(append_model(out, source.vertices, source.indices));
        }
    }
    return out;
}

SettlementMeshes build_city_silhouette(const CitySilhouetteDesc& desc) {
    SilhouetteShape shape;
    shape.merlons = static_cast<int>(std::clamp(desc.wall_merlons, 1U, 8U));
    shape.dome_sides = static_cast<int>(std::clamp(desc.dome_sides, 6U, 12U));
    shape.domes = desc.rank == mapdata::SettlementRank::Capital ? 5
                  : desc.rank == mapdata::SettlementRank::Town  ? 3
                                                                : 1;
    shape.tent_domes = desc.style == CitySilhouetteStyle::TentRoof;
    shape.tent_belfry = shape.tent_domes;
    SettlementMeshes out = build_meshes(shape);
    core::Pcg32 rng(desc.seed, 11U);
    // Architectural variation is generated once. Never exceeds the existing culling/marker heights.
    const float tower = bounded_scale(desc.tower_height) * between(rng, 0.94f, 1.0f);
    const float width = bounded_scale(desc.church_width) * between(rng, 0.94f, 1.0f);
    for (std::size_t kind = 0; kind < kBuildingKindCount; ++kind) {
        const bool tower_kind = kind == static_cast<std::size_t>(BuildingKind::StoneTower) ||
                                kind == static_cast<std::size_t>(BuildingKind::WoodTower) ||
                                kind == static_cast<std::size_t>(BuildingKind::BellTower);
        const bool church_kind = kind == static_cast<std::size_t>(BuildingKind::Church) ||
                                 kind == static_cast<std::size_t>(BuildingKind::TentChurch) ||
                                 kind == static_cast<std::size_t>(BuildingKind::WoodChapel) ||
                                 kind == static_cast<std::size_t>(BuildingKind::Cathedral) ||
                                 kind == static_cast<std::size_t>(BuildingKind::TownCathedral);
        const float xy = church_kind ? width : 1.0f;
        const float z = tower_kind ? tower : 1.0f;
        for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
            const std::size_t mesh = kind * kBuildingLodCount + lod;
            const std::size_t begin = static_cast<std::size_t>(out.meshes[mesh].base_vertex);
            const std::size_t end = static_cast<std::size_t>(out.meshes[mesh + 1].base_vertex);
            for (std::size_t i = begin; i < end; ++i) {
                ModelVertex& v = out.vertices[i];
                v.x *= xy;
                v.y *= xy;
                v.z *= z;
                const Vec3 normal = normalize({v.nx / xy, v.ny / xy, v.nz / z});
                v.nx = normal.x;
                v.ny = normal.y;
                v.nz = normal.z;
                if (desc.style == CitySilhouetteStyle::Timber) {
                    if (v.part == m(BuildingMaterial::Brick) || v.part == m(BuildingMaterial::Whitewash)) {
                        v.part = m(BuildingMaterial::Log);
                    } else if (v.part == m(BuildingMaterial::GreenRoof)) {
                        v.part = m(BuildingMaterial::Roof);
                    }
                }
            }
        }
    }
    return out;
}

SettlementLayout layout_settlements(std::span<const mapdata::SettlementSite> settlements,
                                    const mapdata::MapData& map,
                                    std::span<const RiverVertex> rivers) {
    SettlementLayout out;
    if (map.width == 0 || map.height == 0 || map.heights.size() != map.pixel_count()) {
        return out;
    }
    Planner planner(map, rivers, out);
    // Centres taken so far: a hamlet keeps away from every settlement.
    std::vector<std::pair<float, float>> centres;
    centres.reserve(settlements.size() * 4);
    for (const mapdata::SettlementSite& s : settlements) {
        centres.emplace_back(s.x, s.y);
    }
    const auto clear_of_others = [&centres](float x, float y, float distance) {
        return std::none_of(centres.begin(), centres.end(), [&](const std::pair<float, float>& c) {
            return (c.first - x) * (c.first - x) + (c.second - y) * (c.second - y) < distance * distance;
        });
    };

    for (const mapdata::SettlementSite& s : settlements) {
        if (!planner.land(s.x, s.y)) {
            continue;
        }
        ++out.settlements;
        core::Pcg32 rng(s.seed, static_cast<std::uint64_t>(s.rank) + 1U);
        planner.begin(s.x, s.y, s.province, s.rank);
        lay_out(planner, rng, s.rank);
        planner.end(s.rank != mapdata::SettlementRank::Village);
        planner.outskirts(s);

        const HamletPlan plan = hamlets_of(s.rank);
        for (int h = 0; h < plan.count; ++h) {
            for (int attempt = 0; attempt < 8; ++attempt) {
                const float a = between(rng, 0.0f, 2.0f * kPi);
                const float r = between(rng, plan.r0, plan.r1);
                const float x = s.x + std::cos(a) * r;
                const float y = s.y + std::sin(a) * r;
                if (!planner.land(x, y, s.province) || !clear_of_others(x, y, 7.0f)) {
                    continue;
                }
                core::Pcg32 hamlet(rng.next_u64(), 1U);
                planner.begin(x, y, s.province, mapdata::SettlementRank::Village);
                lay_out(planner, hamlet, mapdata::SettlementRank::Village);
                planner.end(false);
                centres.emplace_back(x, y);
                ++out.hamlets;
                break;
            }
        }
    }
    return out;
}

void clear_forest(ForestTexture& texture, std::span<const SettlementClearing> clearings) {
    if (texture.empty()) {
        return;
    }
    const float cell = static_cast<float>(texture.cell);
    for (const SettlementClearing& c : clearings) {
        const int x0 = std::max(static_cast<int>(std::floor((c.x - c.radius) / cell)), 0);
        const int x1 = std::min(static_cast<int>(std::floor((c.x + c.radius) / cell)),
                                static_cast<int>(texture.width) - 1);
        const int y0 = std::max(static_cast<int>(std::floor((c.y - c.radius) / cell)), 0);
        const int y1 = std::min(static_cast<int>(std::floor((c.y + c.radius) / cell)),
                                static_cast<int>(texture.height) - 1);
        for (int cy = y0; cy <= y1; ++cy) {
            for (int cx = x0; cx <= x1; ++cx) {
                const float dx = (static_cast<float>(cx) + 0.5f) * cell - c.x;
                const float dy = (static_cast<float>(cy) + 0.5f) * cell - c.y;
                if (dx * dx + dy * dy <= c.radius * c.radius) {
                    texture.texels[static_cast<std::size_t>(cy) * texture.width +
                                   static_cast<std::size_t>(cx)] &= 0xFF000000U;
                }
            }
        }
    }
}

SiteLook site_look(const BuildingSite& site,
                   float distance,
                   float pixels_per_unit_at_1,
                   bool include_detail) noexcept {
    SiteLook look;
    if (!(distance > 0.0f) || !(pixels_per_unit_at_1 > 0.0f)) {
        return look;
    }
    const float texel_px = pixels_per_unit_at_1 / distance;  // pixels of one texel at that distance
    const auto shown = [](float px) {
        return std::clamp((px - kBuildingFadePixels) / (0.5f * kBuildingFadePixels), 0.0f, 1.0f);
    };
    if (site.kind >= kMarkerKind - 0.5f) {
        const auto rank = static_cast<std::size_t>(std::clamp(site.rank, 0.0f, 4.0f) + 0.5f);
        if (kMarkerPixels[rank] <= 0.0f) {
            return look;
        }
        const float cutoff = kMarkerMinTexelPixels[rank];
        const float far =
            cutoff <= 0.0f ? 1.0f : std::clamp((texel_px - cutoff) / (0.5f * cutoff), 0.0f, 1.0f);
        const float k = (1.0f - shown(site.length * texel_px)) * far;
        if (k > 0.0f) {
            look.scale = kMarkerPixels[rank] / texel_px * k;
            look.mesh = kMarkerMesh;
        }
        return look;
    }
    const auto kind = static_cast<std::size_t>(std::clamp(site.kind, 0.0f, kMarkerKind - 1.0f) + 0.5f);
    const float look_height = kind == static_cast<std::size_t>(BuildingKind::Outskirts)
                                  ? kOutskirtsLookHeight
                                  : kBuildingHeights[kind];
    const float px = look_height * site.size * texel_px;
    look.scale = shown(px);
    const BuildingDetail detail =
        include_detail ? building_detail(static_cast<BuildingKind>(kind)) : BuildingDetail{};
    look.mesh = detail.mesh != 0 && px >= detail.min_pixels
                    ? detail.mesh
                    : kind * kBuildingLodCount + (px < kBuildingLodPixels ? 1U : 0U);
    return look;
}

}  // namespace pat::engine
