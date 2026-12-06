#include "pat/engine/model_mesh.hpp"

#include <algorithm>
#include <cmath>

namespace pat::engine {

namespace {

Vec3 sub(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 cross3(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

float dot3(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Normal of the plane through a, b, c facing away from `inside`.
Vec3 face_normal(Vec3 a, Vec3 b, Vec3 c, Vec3 inside) {
    Vec3 n = cross3(sub(b, a), sub(c, a));
    if (dot3(n, sub(a, inside)) < 0.0f) {
        n = {-n.x, -n.y, -n.z};
    }
    return n;
}

}  // namespace

ModelMeshBuilder::ModelMeshBuilder(std::vector<ModelVertex>& vertices, std::vector<std::uint16_t>& indices)
    : vertices_(vertices), indices_(indices), base_(static_cast<std::int32_t>(vertices.size())),
      first_index_(static_cast<std::uint32_t>(indices.size())) {}

ModelMeshRange ModelMeshBuilder::finish() const {
    return {first_index_, static_cast<std::uint32_t>(indices_.size()) - first_index_, base_};
}

std::uint16_t ModelMeshBuilder::vertex(Vec3 p, Vec3 n, float part, float shade) {
    const Vec3 u = normalize(n);
    vertices_.push_back({p.x, p.y, p.z, u.x, u.y, u.z, part, shade});
    return static_cast<std::uint16_t>(vertices_.size() - 1U - static_cast<std::size_t>(base_));
}

void ModelMeshBuilder::triangle(std::uint16_t a, std::uint16_t b, std::uint16_t c) {
    indices_.insert(indices_.end(), {a, b, c});
}

void ModelMeshBuilder::cone(int sides, float z0, float r0, float z1, float turn, float shade0, float part) {
    const float h = z1 - z0;
    const std::uint16_t ring0 = ring(sides, z0, r0, turn, part, shade0, [h, r0](float a) {
        return Vec3{std::cos(a) * h, std::sin(a) * h, r0};
    });
    const std::uint16_t apex = vertex({0.0f, 0.0f, z1}, {0.0f, 0.0f, 1.0f}, part, 1.0f);
    for (int i = 0; i < sides; ++i) {
        triangle(
            static_cast<std::uint16_t>(ring0 + i), static_cast<std::uint16_t>(ring0 + (i + 1) % sides), apex);
    }
}

void ModelMeshBuilder::blob(int sides,
                            float z_bottom,
                            std::span<const std::pair<float, float>> rings,
                            float z_top,
                            float turn,
                            float part,
                            Vec3 centre) {
    const float zc = 0.5f * (z_bottom + z_top);
    const float rz = 0.5f * (z_top - z_bottom);
    float rx = 0.0f;
    for (const auto& [z, r] : rings) {
        rx = std::max(rx, r);
    }
    const auto shade_at = [z_bottom, z_top](float z) {
        return 0.55f + 0.45f * (z - z_bottom) / (z_top - z_bottom);
    };
    const std::uint16_t bottom =
        vertex({centre.x, centre.y, centre.z + z_bottom}, {0.0f, 0.0f, -1.0f}, part, 0.5f);
    std::vector<std::uint16_t> firsts;
    for (const auto& [z, r] : rings) {
        const float dz = (z - zc) / (rz * rz);
        firsts.push_back(ring(
            sides,
            z,
            r,
            turn,
            part,
            shade_at(z),
            [r, rx, dz](float a) {
                return Vec3{std::cos(a) * r / (rx * rx), std::sin(a) * r / (rx * rx), dz};
            },
            centre));
    }
    const std::uint16_t top = vertex({centre.x, centre.y, centre.z + z_top}, {0.0f, 0.0f, 1.0f}, part, 1.0f);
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

void ModelMeshBuilder::trunk(float r, float z1) {
    constexpr float kQuarter = 0.25f * kTwoPi * 0.5f;
    const auto radial = [](float a) { return Vec3{std::cos(a), std::sin(a), 0.0f}; };
    const std::uint16_t low = ring(4, -0.05f, r, kQuarter, 0.0f, 0.6f, radial);
    const std::uint16_t high = ring(4, z1, r * 0.8f, kQuarter, 0.0f, 0.9f, radial);
    for (int i = 0; i < 4; ++i) {
        const auto a = static_cast<std::uint16_t>(low + i);
        const auto b = static_cast<std::uint16_t>(low + (i + 1) % 4);
        const auto c = static_cast<std::uint16_t>(high + i);
        const auto d = static_cast<std::uint16_t>(high + (i + 1) % 4);
        triangle(a, b, c);
        triangle(b, d, c);
    }
}

void ModelMeshBuilder::quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 inside, float part, float shade) {
    const Vec3 n = face_normal(a, b, c, inside);
    const std::uint16_t ia = vertex(a, n, part, shade);
    const std::uint16_t ib = vertex(b, n, part, shade);
    const std::uint16_t ic = vertex(c, n, part, shade);
    const std::uint16_t id = vertex(d, n, part, shade);
    triangle(ia, ib, ic);
    triangle(ia, ic, id);
}

void ModelMeshBuilder::flat_triangle(Vec3 a, Vec3 b, Vec3 c, Vec3 inside, float part, float shade) {
    const Vec3 n = face_normal(a, b, c, inside);
    triangle(vertex(a, n, part, shade), vertex(b, n, part, shade), vertex(c, n, part, shade));
}

void ModelMeshBuilder::box(Vec3 lo, Vec3 hi, float part, float shade_low) {
    const Vec3 mid{0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const auto side = [&](Vec3 a, Vec3 b) {  // a wall from the foot edge a-b up to hi.z
        const Vec3 n = face_normal(a, b, {b.x, b.y, hi.z}, mid);
        const std::uint16_t i0 = vertex(a, n, part, shade_low);
        const std::uint16_t i1 = vertex(b, n, part, shade_low);
        const std::uint16_t i2 = vertex({b.x, b.y, hi.z}, n, part, 1.0f);
        const std::uint16_t i3 = vertex({a.x, a.y, hi.z}, n, part, 1.0f);
        triangle(i0, i1, i2);
        triangle(i0, i2, i3);
    };
    side({lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z});
    side({hi.x, lo.y, lo.z}, {hi.x, hi.y, lo.z});
    side({hi.x, hi.y, lo.z}, {lo.x, hi.y, lo.z});
    side({lo.x, hi.y, lo.z}, {lo.x, lo.y, lo.z});
    quad({lo.x, lo.y, hi.z}, {hi.x, lo.y, hi.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}, mid, part, 1.0f);
}

void ModelMeshBuilder::prism(int sides, float r, float z0, float z1, float turn, float part, Vec3 centre) {
    const Vec3 mid{centre.x, centre.y, centre.z + 0.5f * (z0 + z1)};
    const auto at = [&](int i, float z) {
        const float a = turn + kTwoPi * static_cast<float>(i) / static_cast<float>(sides);
        return Vec3{centre.x + std::cos(a) * r, centre.y + std::sin(a) * r, centre.z + z};
    };
    for (int i = 0; i < sides; ++i) {
        const Vec3 a = at(i, z0);
        const Vec3 b = at(i + 1, z0);
        const Vec3 n = face_normal(a, b, at(i + 1, z1), mid);
        const std::uint16_t i0 = vertex(a, n, part, 0.8f);
        const std::uint16_t i1 = vertex(b, n, part, 0.8f);
        const std::uint16_t i2 = vertex(at(i + 1, z1), n, part, 1.0f);
        const std::uint16_t i3 = vertex(at(i, z1), n, part, 1.0f);
        triangle(i0, i1, i2);
        triangle(i0, i2, i3);
    }
    const std::uint16_t top = vertex({centre.x, centre.y, centre.z + z1}, {0.0f, 0.0f, 1.0f}, part, 1.0f);
    const std::uint16_t rim =
        ring(sides, z1, r, turn, part, 1.0f, [](float) { return Vec3{0.0f, 0.0f, 1.0f}; }, centre);
    for (int i = 0; i < sides; ++i) {
        triangle(top, static_cast<std::uint16_t>(rim + i), static_cast<std::uint16_t>(rim + (i + 1) % sides));
    }
}

void ModelMeshBuilder::pyramid(int sides, float r, float z0, float z1, float turn, float part, Vec3 centre) {
    const Vec3 apex{centre.x, centre.y, centre.z + z1};
    const Vec3 mid{centre.x, centre.y, centre.z + z0};
    const auto at = [&](int i) {
        const float a = turn + kTwoPi * static_cast<float>(i) / static_cast<float>(sides);
        return Vec3{centre.x + std::cos(a) * r, centre.y + std::sin(a) * r, centre.z + z0};
    };
    for (int i = 0; i < sides; ++i) {
        const Vec3 a = at(i);
        const Vec3 b = at(i + 1);
        const Vec3 n = face_normal(a, b, apex, mid);
        triangle(vertex(a, n, part, 0.85f), vertex(b, n, part, 0.85f), vertex(apex, n, part, 1.0f));
    }
}

void ModelMeshBuilder::gable_roof(float x0,
                                  float x1,
                                  float half_w,
                                  float z_eave,
                                  float z_ridge,
                                  float overhang,
                                  float part,
                                  float gable_part) {
    const float w = half_w + overhang;
    const float drop = overhang * (z_ridge - z_eave) / half_w;  // the eaves continue the roof slope
    const float xa = x0 - overhang * 0.5f;
    const float xb = x1 + overhang * 0.5f;
    const Vec3 inside{0.5f * (x0 + x1), 0.0f, z_eave};
    // The two slopes.
    quad({xa, -w, z_eave - drop},
         {xb, -w, z_eave - drop},
         {xb, 0.0f, z_ridge},
         {xa, 0.0f, z_ridge},
         inside,
         part,
         0.9f);
    quad({xa, w, z_eave - drop},
         {xb, w, z_eave - drop},
         {xb, 0.0f, z_ridge},
         {xa, 0.0f, z_ridge},
         inside,
         part,
         0.9f);
    // The gables close the triangle between the walls and the ridge.
    flat_triangle(
        {x0, -half_w, z_eave}, {x0, half_w, z_eave}, {x0, 0.0f, z_ridge}, inside, gable_part, 0.95f);
    flat_triangle(
        {x1, -half_w, z_eave}, {x1, half_w, z_eave}, {x1, 0.0f, z_ridge}, inside, gable_part, 0.95f);
}

}  // namespace pat::engine
