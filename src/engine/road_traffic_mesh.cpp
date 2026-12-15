#include "pat/engine/road_traffic.hpp"
#include "pat/engine/settlements.hpp"

#include <array>
#include <cstddef>

namespace pat::engine {

namespace {

constexpr float part(BuildingMaterial material) {
    return static_cast<float>(material);
}

constexpr float kWood = part(BuildingMaterial::Log);
constexpr float kIron = part(BuildingMaterial::Ink);
constexpr float kCloth = part(BuildingMaterial::Canvas);
constexpr float kChestnut = part(BuildingMaterial::Brick);

struct CrossSection {
    Vec3 centre;
    float half_length;
    float half_width;
};

// Horizontal cross-sections keep angled limbs and runners flat at ground contact.
void column(ModelMeshBuilder& mesh, CrossSection bottom, CrossSection top, float material) {
    const auto corners = [](CrossSection section) {
        const float x = section.half_length;
        const float y = section.half_width;
        return std::array{section.centre + Vec3{-x, -y, 0.0f},
                          section.centre + Vec3{x, -y, 0.0f},
                          section.centre + Vec3{x, y, 0.0f},
                          section.centre + Vec3{-x, y, 0.0f}};
    };
    const auto lo = corners(bottom);
    const auto hi = corners(top);
    const Vec3 inside = (bottom.centre + top.centre) * 0.5f;
    for (std::size_t i = 0; i < lo.size(); ++i) {
        const std::size_t next = (i + 1) % lo.size();
        mesh.quad(lo[i], lo[next], hi[next], hi[i], inside, material, 0.85f);
    }
    mesh.quad(hi[0], hi[1], hi[2], hi[3], inside, material, 1.0f);
}

void horse(ModelMeshBuilder& mesh) {
    mesh.box({0.09f, -0.084f, 0.165f}, {0.405f, 0.084f, 0.292f}, kChestnut);
    column(
        mesh, {{0.365f, 0.0f, 0.206f}, 0.05f, 0.064f}, {{0.474f, 0.0f, 0.402f}, 0.038f, 0.037f}, kChestnut);
    mesh.box({0.435f, -0.047f, 0.333f}, {0.56f, 0.047f, 0.407f}, kChestnut);
    mesh.box({0.527f, -0.035f, 0.312f}, {0.593f, 0.035f, 0.371f}, kWood);
    column(mesh, {{0.046f, 0.0f, 0.095f}, 0.016f, 0.023f}, {{0.105f, 0.0f, 0.245f}, 0.016f, 0.027f}, kIron);
    for (const float side : {-1.0f, 1.0f}) {
        const float y = side * 0.057f;
        column(mesh,
               {{0.13f + side * 0.026f, y, 0.0f}, 0.019f, 0.021f},
               {{0.14f, y, 0.182f}, 0.033f, 0.024f},
               kWood);
        column(mesh,
               {{0.375f - side * 0.030f, y, 0.0f}, 0.018f, 0.021f},
               {{0.373f, y, 0.183f}, 0.026f, 0.024f},
               kWood);
        mesh.box({0.451f, side * 0.026f - 0.009f, 0.401f}, {0.477f, side * 0.026f + 0.009f, 0.455f}, kWood);
    }
}

void wagon_load(ModelMeshBuilder& mesh, float bed_z) {
    mesh.box({-0.605f, -0.12f, bed_z}, {-0.126f, 0.12f, bed_z + 0.09f}, kWood);
    mesh.box({-0.564f, -0.088f, bed_z + 0.085f}, {-0.35f, 0.086f, bed_z + 0.173f}, kCloth);
    mesh.box({-0.308f, -0.082f, bed_z + 0.082f}, {-0.163f, 0.077f, bed_z + 0.143f}, kChestnut);
    for (const float side : {-1.0f, 1.0f}) {
        const float y = side * 0.095f;
        mesh.box({-0.183f, y - 0.013f, bed_z + 0.013f}, {0.325f, y + 0.013f, bed_z + 0.045f}, kWood);
    }
}

void wheel(ModelMeshBuilder& mesh, float side) {
    constexpr float kRadius = 0.145f;
    constexpr float kDiagonal = 0.70710678f;
    constexpr std::array kRim = {Vec3{1.0f, 0.0f, 0.0f},
                                 Vec3{kDiagonal, 0.0f, kDiagonal},
                                 Vec3{0.0f, 0.0f, 1.0f},
                                 Vec3{-kDiagonal, 0.0f, kDiagonal},
                                 Vec3{-1.0f, 0.0f, 0.0f},
                                 Vec3{-kDiagonal, 0.0f, -kDiagonal},
                                 Vec3{0.0f, 0.0f, -1.0f},
                                 Vec3{kDiagonal, 0.0f, -kDiagonal}};
    const Vec3 hub{-0.369f, side * 0.148f, kRadius};
    const Vec3 width{0.0f, side * 0.014f, 0.0f};
    const Vec3 towards_axle = hub - width;
    for (std::size_t i = 0; i < kRim.size(); ++i) {
        const Vec3 a = kRim[i];
        const Vec3 b = kRim[(i + 1) % kRim.size()];
        const Vec3 outer_a = hub + a * kRadius;
        const Vec3 outer_b = hub + b * kRadius;
        mesh.quad(outer_a, outer_b, hub + b * 0.105f, hub + a * 0.105f, towards_axle, kIron, 0.88f);
        mesh.quad(outer_a, outer_a - width, outer_b - width, outer_b, hub, kIron, 0.82f);
    }
    const Vec3 spoke = hub - width * 0.5f;
    constexpr float kReach = 0.119f;
    constexpr float kHalfSpoke = 0.017f;
    mesh.quad(spoke + Vec3{-kReach, 0.0f, -kHalfSpoke},
              spoke + Vec3{kReach, 0.0f, -kHalfSpoke},
              spoke + Vec3{kReach, 0.0f, kHalfSpoke},
              spoke + Vec3{-kReach, 0.0f, kHalfSpoke},
              towards_axle,
              kWood,
              1.0f);
    mesh.quad(spoke + Vec3{-kHalfSpoke, 0.0f, -kReach},
              spoke + Vec3{kHalfSpoke, 0.0f, -kReach},
              spoke + Vec3{kHalfSpoke, 0.0f, kReach},
              spoke + Vec3{-kHalfSpoke, 0.0f, kReach},
              towards_axle,
              kWood,
              1.0f);
}

void cart(ModelMeshBuilder& mesh) {
    horse(mesh);
    wagon_load(mesh, 0.17f);
    mesh.box({-0.395f, -0.157f, 0.126f}, {-0.343f, 0.157f, 0.173f}, kWood);
    wheel(mesh, -1.0f);
    wheel(mesh, 1.0f);
}

void sleigh(ModelMeshBuilder& mesh) {
    horse(mesh);
    wagon_load(mesh, 0.12f);
    for (const float side : {-1.0f, 1.0f}) {
        const float y = side * 0.103f;
        mesh.box({-0.612f, y - 0.024f, 0.0f}, {-0.176f, y + 0.024f, 0.044f}, kIron);
        column(mesh, {{-0.202f, y, 0.0f}, 0.026f, 0.024f}, {{-0.113f, y, 0.101f}, 0.023f, 0.024f}, kIron);
        for (const float x : {-0.477f, -0.243f}) {
            mesh.box({x - 0.025f, y - 0.021f, 0.043f}, {x + 0.025f, y + 0.021f, 0.128f}, kWood);
        }
    }
}

void walker(ModelMeshBuilder& mesh, float x, float y, float stride, float coat) {
    const Vec3 foot{x, y, 0.0f};
    column(mesh,
           {foot + Vec3{0.0f, 0.0f, 0.087f}, 0.059f, 0.061f},
           {foot + Vec3{0.018f, 0.0f, 0.256f}, 0.045f, 0.077f},
           coat);
    mesh.box(foot + Vec3{-0.012f, -0.038f, 0.25f}, foot + Vec3{0.064f, 0.038f, 0.322f}, kCloth);
    mesh.box(foot + Vec3{-0.023f, -0.045f, 0.308f}, foot + Vec3{0.068f, 0.045f, 0.345f}, kWood);
    for (const float side : {-1.0f, 1.0f}) {
        const float leg_y = side * 0.028f;
        column(mesh,
               {foot + Vec3{side * stride, leg_y, 0.0f}, 0.026f, 0.023f},
               {foot + Vec3{0.0f, leg_y, 0.128f}, 0.02f, 0.023f},
               kIron);
    }
}

void pedestrians(ModelMeshBuilder& mesh) {
    walker(mesh, 0.256f, -0.068f, 0.052f, kChestnut);
    walker(mesh, -0.046f, 0.106f, -0.047f, part(BuildingMaterial::GreenRoof));
    walker(mesh, -0.32f, -0.055f, 0.038f, kCloth);
}

void cattle(ModelMeshBuilder& mesh, float x, float y, float hide) {
    const Vec3 foot{x, y, 0.0f};
    mesh.box(foot + Vec3{-0.144f, -0.075f, 0.101f}, foot + Vec3{0.103f, 0.075f, 0.236f}, hide);
    mesh.box(foot + Vec3{0.081f, -0.046f, 0.14f}, foot + Vec3{0.201f, 0.046f, 0.23f}, hide);
    mesh.box(foot + Vec3{0.173f, -0.034f, 0.122f}, foot + Vec3{0.218f, 0.034f, 0.183f}, kWood);
    mesh.box(foot + Vec3{0.135f, -0.067f, 0.214f}, foot + Vec3{0.158f, 0.067f, 0.245f}, kCloth);
    for (const float side : {-1.0f, 1.0f}) {
        const float leg_y = side * 0.048f;
        for (const float leg_x : {-0.107f, 0.07f}) {
            mesh.box(foot + Vec3{leg_x - 0.021f, leg_y - 0.019f, 0.0f},
                     foot + Vec3{leg_x + 0.021f, leg_y + 0.019f, 0.121f},
                     kWood);
        }
    }
}

void herd(ModelMeshBuilder& mesh) {
    cattle(mesh, 0.266f, 0.033f, kChestnut);
    cattle(mesh, -0.071f, -0.125f, kWood);
    cattle(mesh, -0.301f, 0.095f, kCloth);
}

}  // namespace

RoadTrafficMeshes build_road_traffic_meshes() {
    RoadTrafficMeshes out;
    const std::array kinds = {cart, sleigh, pedestrians, herd};
    static_assert(kinds.size() == kRoadTrafficKindCount);
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        ModelMeshBuilder mesh(out.vertices, out.indices);
        kinds[i](mesh);
        out.meshes[i] = mesh.finish();
    }
    return out;
}

}  // namespace pat::engine
