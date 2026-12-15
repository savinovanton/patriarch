#include "pat/engine/bird_flocks.hpp"

#include "pat/core/rng.hpp"
#include "pat/engine/smoke_mist.hpp"

#include <algorithm>
#include <cmath>

namespace pat::engine {

namespace {

constexpr std::uint32_t kWaterSpacing = 24;
constexpr float kFormationReach = 7.0f;
constexpr float kMinBirdPixels = 2.8f;

float unit(core::Pcg32& random) {
    return static_cast<float>(random.next_u32() >> 8U) / 16777216.0f;
}

bool on_map(const mapdata::MapData& map, float x, float y) {
    return x >= 0.0f && y >= 0.0f && x < static_cast<float>(map.width) && y < static_cast<float>(map.height);
}

BirdFlock make_flock(const mapdata::MapData& map,
                     const TerrainGeometry& geometry,
                     Vec3 anchor,
                     Vec3 along,
                     bool town,
                     std::uint32_t seed) {
    core::Pcg32 random(seed, core::fnv1a64("bird-drift"));
    const Vec3 across{-along.y, along.x, 0.0f};
    const float lengthwise = std::lerp(5.5f, 9.5f, unit(random));
    const float crosswise = std::lerp(2.4f, town ? 5.3f : 3.8f, unit(random));
    constexpr std::array<Vec3, 6> kLoop = {{{-0.95f, -0.22f, 0.3f},
                                            {-0.33f, -0.95f, 0.7f},
                                            {0.69f, -0.68f, 0.4f},
                                            {1.0f, 0.30f, -0.1f},
                                            {0.25f, 1.0f, -0.5f},
                                            {-0.71f, 0.62f, -0.2f}}};
    BirdFlock flock;
    flock.phase = unit(random);
    flock.seed = seed;
    flock.period_s = (town ? 25.0f : 32.0f) * std::lerp(0.85f, 1.15f, unit(random));
    flock.size = (town ? 4U : 6U) + random.bounded(5U);
    for (std::size_t i = 0; i < flock.path.size(); ++i) {
        const Vec3 p = kLoop[i];
        const Vec3 offset = along * (p.x * lengthwise) + across * (p.y * crosswise);
        flock.path[i] = anchor + offset + Vec3{0.0f, 0.0f, p.z};
        flock.radius = std::max(flock.radius, length(offset));
    }
    flock.radius += kFormationReach;

    // Plan one flight level above the whole route and formation, including the terrain sampler's apron.
    // Flying over the edge of a bank doesn't make the flock follow the tributary or bob with the relief.
    const auto left = static_cast<std::uint32_t>(std::max(0.0f, anchor.x - flock.radius - 1.0f));
    const auto top = static_cast<std::uint32_t>(std::max(0.0f, anchor.y - flock.radius - 1.0f));
    const auto right = static_cast<std::uint32_t>(
        std::min(static_cast<float>(map.width - 1U), anchor.x + flock.radius + 1.0f));
    const auto bottom = static_cast<std::uint32_t>(
        std::min(static_cast<float>(map.height - 1U), anchor.y + flock.radius + 1.0f));
    std::uint16_t highest = map.sea_level;
    for (std::uint32_t y = top; y <= bottom; ++y) {
        for (std::uint32_t x = left; x <= right; ++x) {
            highest = std::max(highest, map.surface_height(map.index(x, y)));
        }
    }
    anchor.z = geometry.world_z(static_cast<float>(highest)) + (town ? 4.5f : 6.0f);
    flock.centre = anchor;
    for (Vec3& p : flock.path) {
        p.z += anchor.z;
    }
    return flock;
}

Vec3 drift_point(const BirdFlock& flock, float phase) {
    const float segment = (phase - std::floor(phase)) * static_cast<float>(flock.path.size());
    const auto i = std::min(static_cast<std::size_t>(segment), flock.path.size() - 1);
    const Vec3 a = flock.path[i];
    const Vec3 b = flock.path[(i + 1) % flock.path.size()];
    return a + (b - a) * (segment - static_cast<float>(i));
}

BirdKind bird_kind(float winter, float autumn) {
    if (winter >= 0.66f) {
        return BirdKind::Crow;
    }
    // The existing palette distinguishes spring thaw from the autumn tint and the summer greens.
    if (autumn >= 0.24f || winter >= 0.15f) {
        return BirdKind::Goose;
    }
    return BirdKind::Crane;
}

void bird_model(ModelMeshBuilder& mesh, BirdKind kind) {
    constexpr float kBody = 0.0f;
    constexpr float kWing = 1.0f;  // Animated outboard of the shoulder in vs_bird.
    const Vec3 centre{};
    const Vec3 left{-0.05f, -0.105f, 0.0f};
    const Vec3 right{-0.05f, 0.105f, 0.0f};
    const Vec3 high{-0.07f, 0.0f, 0.092f};
    const Vec3 low{-0.05f, 0.0f, -0.075f};
    const Vec3 front{0.24f, 0.0f, 0.018f};
    const Vec3 rump{-0.28f, 0.0f, 0.018f};
    for (const Vec3 side : {left, right}) {
        mesh.flat_triangle(front, side, high, centre, kBody, 1.0f);
        mesh.flat_triangle(rump, side, high, centre, kBody, 0.90f);
        mesh.flat_triangle(front, side, low, centre, kBody, 0.77f);
        mesh.flat_triangle(rump, side, low, centre, kBody, 0.72f);
    }

    const float span = kind == BirdKind::Crane ? 0.66f : (kind == BirdKind::Goose ? 0.59f : 0.52f);
    const float tip_x = kind == BirdKind::Crow ? -0.21f : -0.06f;
    for (const float side : {-1.0f, 1.0f}) {
        const Vec3 leading{0.17f, side * 0.105f, 0.015f};
        const Vec3 trailing{-0.21f, side * 0.105f, 0.015f};
        const Vec3 wrist{0.09f, side * (span * 0.59f), 0.033f};
        const Vec3 elbow{-0.20f, side * (span * 0.59f), 0.033f};
        const Vec3 tip{tip_x, side * span, 0.020f};
        mesh.quad(leading, wrist, elbow, trailing, low, kWing, 0.91f);
        mesh.flat_triangle(wrist, tip, elbow, low, kWing, 0.56f);
    }

    const float tail_x = kind == BirdKind::Crow ? -0.47f : -0.38f;
    const float tail_width = kind == BirdKind::Crow ? 0.12f : 0.045f;
    mesh.flat_triangle(rump, {tail_x, -tail_width, 0.030f}, {tail_x, tail_width, 0.030f}, low, kBody, 0.74f);

    const float neck_end = kind == BirdKind::Crane ? 0.52f : (kind == BirdKind::Goose ? 0.40f : 0.27f);
    const float neck_height = kind == BirdKind::Goose ? 0.10f : 0.06f;
    const float neck_width = kind == BirdKind::Crow ? 0.060f : 0.044f;
    const Vec3 head_top{neck_end, 0.0f, neck_height + 0.045f};
    const Vec3 head_low{neck_end, 0.0f, neck_height - 0.045f};
    const Vec3 bill{neck_end + (kind == BirdKind::Crane ? 0.13f : 0.075f), 0.0f, neck_height};
    for (const float side : {-1.0f, 1.0f}) {
        const Vec3 neck{neck_end * 0.90f, side * neck_width, neck_height};
        mesh.flat_triangle(head_top, neck, high, centre, kBody, 0.98f);
        mesh.flat_triangle(head_low, neck, front, centre, kBody, 0.83f);
        mesh.flat_triangle(head_top, bill, neck, centre, kBody, 0.72f);
        mesh.flat_triangle(bill, head_low, neck, centre, kBody, 0.70f);
    }
    if (kind == BirdKind::Crane) {
        for (const float side : {-1.0f, 1.0f}) {
            mesh.flat_triangle(
                rump, {-0.58f, side * 0.07f, -0.035f}, {-0.54f, side * 0.035f, -0.035f}, low, kBody, 0.52f);
        }
    }
}

}  // namespace

BirdFlockLayout layout_bird_flocks(const mapdata::MapData& map,
                                   const TerrainGeometry& geometry,
                                   std::span<const mapdata::SettlementSite> settlements,
                                   std::span<const MistSite> water) {
    BirdFlockLayout layout;
    for (const mapdata::SettlementSite& site : settlements) {
        if ((site.rank != mapdata::SettlementRank::Town && site.rank != mapdata::SettlementRank::Capital) ||
            !on_map(map, site.x, site.y) ||
            !map.is_land(map.index(static_cast<std::uint32_t>(site.x), static_cast<std::uint32_t>(site.y)))) {
            continue;
        }
        core::Pcg32 random(site.seed, core::fnv1a64("town-bird-bearing"));
        const float turn = unit(random) * ModelMeshBuilder::kTwoPi;
        layout.towns.push_back(make_flock(
            map, geometry, {site.x, site.y, 0.0f}, {std::cos(turn), std::sin(turn), 0.0f}, true, site.seed));
    }

    // Reuse the river and lake-shore placements for mist, with one flock per larger cell.
    if (water.empty()) {
        return layout;
    }
    const std::uint32_t columns = (map.width + kWaterSpacing - 1U) / kWaterSpacing;
    const std::uint32_t rows = (map.height + kWaterSpacing - 1U) / kWaterSpacing;
    std::vector<bool> occupied(static_cast<std::size_t>(columns) * rows);
    for (const MistSite& site : water) {
        if (!on_map(map, site.x, site.y)) {
            continue;
        }
        const auto x = static_cast<std::uint32_t>(site.x) / kWaterSpacing;
        const auto y = static_cast<std::uint32_t>(site.y) / kWaterSpacing;
        const std::size_t i = static_cast<std::size_t>(y) * columns + x;
        if (occupied[i]) {
            continue;
        }
        occupied[i] = true;
        layout.water.push_back(make_flock(map,
                                          geometry,
                                          {site.x, site.y, 0.0f},
                                          {site.tx, site.ty, 0.0f},
                                          false,
                                          static_cast<std::uint32_t>(site.seed * 16777215.0f)));
    }
    return layout;
}

BirdKind place_birds(const BirdFlockLayout& layout,
                     const Frustum& frustum,
                     Vec3 eye,
                     float pixels_per_unit_at_1,
                     float winter,
                     float autumn,
                     float strength,
                     float time_s,
                     std::vector<BirdInstance>& instances) {
    const BirdKind kind = bird_kind(winter, autumn);
    instances.clear();
    if (!(strength > 0.0f && pixels_per_unit_at_1 > 0.0f) || !std::isfinite(time_s)) {
        return kind;
    }
    const bool crow = kind == BirdKind::Crow;
    const auto& flocks = crow ? layout.towns : layout.water;
    const float scale = crow ? 0.51f : 0.56f;
    const float frequency = crow ? 2.6f : (kind == BirdKind::Crane ? 1.65f : 2.15f);
    const float max_distance = pixels_per_unit_at_1 * scale / kMinBirdPixels;
    const float wing_time = std::fmod(time_s, 1.0f / frequency) * frequency;
    for (const BirdFlock& flock : flocks) {
        const Vec3 delta = flock.centre - eye;
        const Vec3 bounds{flock.radius, flock.radius, 2.0f};
        if (dot(delta, delta) >= max_distance * max_distance ||
            !frustum.intersects_aabb(flock.centre - bounds, flock.centre + bounds)) {
            continue;
        }

        const float phase = std::fmod(time_s, flock.period_s) / flock.period_s + flock.phase;
        const Vec3 leader = drift_point(flock, phase);
        Vec3 heading = drift_point(flock, phase + 0.035f) - drift_point(flock, phase - 0.035f);
        heading.z = 0.0f;
        heading = normalize(heading);
        const Vec3 lateral{-heading.y, heading.x, 0.0f};
        core::Pcg32 random(flock.seed, core::fnv1a64("bird-formation"));
        const std::uint32_t count =
            static_cast<std::uint32_t>(std::ceil(static_cast<float>(flock.size) * std::min(strength, 1.0f)));
        const float texel_pixels = pixels_per_unit_at_1 / std::max(length(delta), 1.0f);
        const float fade = std::clamp((texel_pixels * scale - kMinBirdPixels) / 1.5f, 0.0f, 1.0f);
        for (std::uint32_t i = 0; i < count; ++i) {
            const float row = static_cast<float>((i + 1U) / 2U);
            const float wing = i % 2U == 0 ? 1.0f : -1.0f;
            const float trail = crow ? std::lerp(-1.9f, 1.9f, unit(random)) : -row * 0.72f;
            const float spread = crow ? std::lerp(-2.2f, 2.2f, unit(random)) : row * wing * 0.82f;
            Vec3 position = leader + heading * trail + lateral * spread;
            const float phase_offset = unit(random);
            const float wing_phase = (wing_time + phase_offset) * ModelMeshBuilder::kTwoPi;
            position.z += std::lerp(-0.45f, 0.45f, unit(random)) + 0.13f * std::cos(wing_phase);
            const float body_scale = scale * fade * std::lerp(0.86f, 1.14f, unit(random));
            instances.push_back({position,
                                 body_scale,
                                 heading.x,
                                 heading.y,
                                 0.84f * std::sin(wing_phase),
                                 static_cast<float>(kind)});
            if (instances.size() == kMaxBirdInstances) {
                return kind;
            }
        }
    }
    return kind;
}

BirdMeshes build_bird_meshes() {
    BirdMeshes meshes;
    for (std::size_t i = 0; i < meshes.ranges.size(); ++i) {
        ModelMeshBuilder mesh(meshes.vertices, meshes.indices);
        bird_model(mesh, static_cast<BirdKind>(i));
        meshes.ranges[i] = mesh.finish();
    }
    return meshes;
}

}  // namespace pat::engine
