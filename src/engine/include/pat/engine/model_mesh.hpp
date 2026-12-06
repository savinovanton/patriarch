#pragma once

#include "pat/engine/math.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// Procedural low-poly models of the map (E5-A8 trees, E5-A11 settlements): one vertex format, one index
// format and one builder for every instanced model, so the trees and the buildings share the instancing of
// the map view (the placement compute pass appends instances per mesh, one indirect draw per mesh). No
// graphics API here - everything is testable without a GPU.

namespace pat::engine {

/// Must match ModelVertexIn in terrain.hlsl (32 bytes). Model space: z up from 0 (the ground), x and y
/// around the foot of the model.
struct ModelVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float nx = 0.0f;  ///< Unit normal.
    float ny = 0.0f;
    float nz = 1.0f;
    /// What the surface is: for trees 0 = trunk, 1 = crown; for buildings a BuildingMaterial.
    float part = 0.0f;
    float shade = 1.0f;  ///< Self-shading 0..1: the inside and the lower edges are darker.
};
static_assert(sizeof(ModelVertex) == 32, "ModelVertex must match ModelVertexIn in terrain.hlsl");

struct ModelMeshRange {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;  ///< Triangle list.
    std::int32_t base_vertex = 0;   ///< Indices are relative to it.
};

/// Builds one mesh into shared vertex and index buffers; indices are relative to the mesh's first vertex.
/// Cull mode of the map view is "none", so the winding of the triangles does not matter; the normals do.
class ModelMeshBuilder {
public:
    ModelMeshBuilder(std::vector<ModelVertex>& vertices, std::vector<std::uint16_t>& indices);

    [[nodiscard]] ModelMeshRange finish() const;

    std::uint16_t vertex(Vec3 p, Vec3 n, float part, float shade);
    void triangle(std::uint16_t a, std::uint16_t b, std::uint16_t c);

    // ---- smooth shapes (trees, domes)

    /// A ring of `sides` vertices at height z; the normal of each comes from `normal(angle)`.
    template <typename NormalFn>
    std::uint16_t ring(
        int sides, float z, float r, float turn, float part, float shade, NormalFn normal, Vec3 centre = {}) {
        std::uint16_t first = 0;
        for (int i = 0; i < sides; ++i) {
            const float a = turn + kTwoPi * static_cast<float>(i) / static_cast<float>(sides);
            const std::uint16_t v =
                vertex({centre.x + std::cos(a) * r, centre.y + std::sin(a) * r, centre.z + z},
                       normal(a),
                       part,
                       shade);
            if (i == 0) {
                first = v;
            }
        }
        return first;
    }

    /// Side of a cone (one tier of a spruce): a ring at z0 and the apex at z1, no base; smooth normals.
    void cone(int sides, float z0, float r0, float z1, float turn, float shade0, float part = 1.0f);

    /// A closed round body: a bottom point, rings (z, radius) and a top point; normals of the ellipsoid
    /// through them. `centre` moves it (a dome on a drum off the axis).
    void blob(int sides,
              float z_bottom,
              std::span<const std::pair<float, float>> rings,
              float z_top,
              float turn,
              float part = 1.0f,
              Vec3 centre = {});

    /// An open square trunk from just below the ground to z1 (part 0).
    void trunk(float r, float z1);

    // ---- flat-shaded shapes (buildings)

    /// A flat quad a-b-c-d (a planar convex polygon in order); the normal faces away from `inside`.
    void quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 inside, float part, float shade);
    /// A flat triangle; the normal faces away from `inside`.
    void flat_triangle(Vec3 a, Vec3 b, Vec3 c, Vec3 inside, float part, float shade);
    /// An axis-aligned box without its bottom face; the walls are darker at the foot (`shade_low`).
    void box(Vec3 lo, Vec3 hi, float part, float shade_low = 0.8f);
    /// A regular prism of `sides` flat walls from z0 to z1 around `centre` with its top face.
    void prism(int sides, float r, float z0, float z1, float turn, float part, Vec3 centre = {});
    /// A pyramid (or a tent roof) of `sides` flat faces: base ring of radius r at z0, apex at z1.
    void pyramid(int sides, float r, float z0, float z1, float turn, float part, Vec3 centre = {});
    /// A gable roof along x from x0 to x1 over a house of half width `half_w`: eaves at z_eave (with
    /// `overhang` beyond the walls), ridge at z_ridge, the two gable triangles in `gable_part`.
    void gable_roof(float x0,
                    float x1,
                    float half_w,
                    float z_eave,
                    float z_ridge,
                    float overhang,
                    float part,
                    float gable_part);

    static constexpr float kTwoPi = 6.28318531f;

private:
    std::vector<ModelVertex>& vertices_;
    std::vector<std::uint16_t>& indices_;
    std::int32_t base_ = 0;
    std::uint32_t first_index_ = 0;
};

}  // namespace pat::engine
