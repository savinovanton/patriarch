#include "pat/engine/river_vessels.hpp"

#include "pat/core/rng.hpp"

#include <algorithm>

namespace pat::engine {

namespace {

constexpr float kBroadHalfWidth = 1.0f;
constexpr float kMinReachLength = 6.0f;

void add_site(VesselLayout& layout, std::uint32_t first, std::uint32_t last, core::Pcg32& random) {
    const RiverVertex& a = layout.points[first];
    if (layout.points[last].along - a.along < kMinReachLength) {
        return;
    }

    const auto unit = [&] { return static_cast<float>(random.next_u32() >> 8U) / 16777216.0f; };
    const bool broad = a.half_width >= kBroadHalfWidth;
    const VesselKind kind =
        broad ? (unit() < 0.55f ? VesselKind::Boat : VesselKind::Barge) : VesselKind::Raft;
    const float bank = unit() < 0.5f ? -1.0f : 1.0f;
    const float lane = bank * (broad ? std::lerp(0.10f, 0.20f, unit()) : 0.06f);
    const float base_speed = kind == VesselKind::Boat ? 0.72f : kind == VesselKind::Barge ? 0.55f : 0.43f;
    const float speed = base_speed * std::lerp(0.75f, 1.25f, unit());

    float min_x = a.x;
    float max_x = a.x;
    float min_y = a.y;
    float max_y = a.y;
    float min_half_width = a.half_width;
    for (std::uint32_t i = first + 1; i <= last; ++i) {
        const RiverVertex& p = layout.points[i];
        min_x = std::min(min_x, p.x);
        max_x = std::max(max_x, p.x);
        min_y = std::min(min_y, p.y);
        max_y = std::max(max_y, p.y);
        min_half_width = std::min(min_half_width, p.half_width);
    }
    layout.sites.push_back({.first = first,
                            .last = last,
                            .kind = kind,
                            .seed = unit(),
                            .lane = lane,
                            .phase = std::lerp(0.12f, 0.88f, unit()),
                            .speed = speed,
                            .min_half_width = min_half_width,
                            .x = (min_x + max_x) * 0.5f,
                            .y = (min_y + max_y) * 0.5f,
                            .radius = std::hypot(max_x - min_x, max_y - min_y) * 0.5f + 2.0f});
    ++layout.per_kind[static_cast<std::size_t>(kind)];
}

constexpr float kHull = 0.0f;
constexpr float kDeck = 1.0f;
constexpr float kCanvas = 2.0f;
constexpr float kCargo = 3.0f;
constexpr float kRigging = 4.0f;

void hull(ModelMeshBuilder& mesh, float length, float half_width, float freeboard, float bow_width) {
    const std::array<Vec3, 8> rim = {{{length, bow_width, freeboard * 1.28f},
                                      {length * 0.39f, half_width, freeboard},
                                      {-length * 0.58f, half_width, freeboard},
                                      {-length, half_width * 0.58f, freeboard * 1.16f},
                                      {-length, -half_width * 0.58f, freeboard * 1.16f},
                                      {-length * 0.58f, -half_width, freeboard},
                                      {length * 0.39f, -half_width, freeboard},
                                      {length, -bow_width, freeboard * 1.28f}}};
    const Vec3 inside{0, 0, freeboard * 0.5f};
    const Vec3 deck{0, 0, freeboard * 0.90f};
    for (std::size_t i = 0; i < rim.size(); ++i) {
        const Vec3 a = rim[i];
        const Vec3 b = rim[(i + 1) % rim.size()];
        mesh.quad(
            {a.x * 0.90f, a.y * 0.70f, 0.0f}, {b.x * 0.90f, b.y * 0.70f, 0.0f}, b, a, inside, kHull, 0.83f);
        mesh.flat_triangle(a, b, deck, inside, kDeck, 1.0f);
    }
}

void boat(ModelMeshBuilder& mesh) {
    hull(mesh, 0.84f, 0.23f, 0.13f, 0.035f);
    mesh.box({-0.05f, -0.024f, 0.13f}, {0.003f, 0.024f, 0.82f}, kRigging);
    const Vec3 head{0.20f, 0.01f, 0.76f};
    const Vec3 throat{-0.05f, 0.01f, 0.77f};
    const Vec3 clew{-0.53f, 0.18f, 0.24f};
    const Vec3 tack{0.27f, 0.10f, 0.29f};
    const Vec3 belly{-0.12f, 0.19f, 0.48f};
    const Vec3 leeward{0, 0, 0.5f};
    mesh.flat_triangle(head, throat, belly, leeward, kCanvas, 1.0f);
    mesh.flat_triangle(throat, clew, belly, leeward, kCanvas, 0.92f);
    mesh.flat_triangle(clew, tack, belly, leeward, kCanvas, 0.89f);
    mesh.flat_triangle(tack, head, belly, leeward, kCanvas, 0.97f);
}

void barge(ModelMeshBuilder& mesh) {
    hull(mesh, 0.93f, 0.34f, 0.18f, 0.14f);
    mesh.box({-0.60f, -0.23f, 0.17f}, {-0.21f, 0.23f, 0.42f}, kCargo);
    mesh.gable_roof(-0.60f, -0.21f, 0.23f, 0.42f, 0.52f, 0.035f, kCanvas, kCargo);
    mesh.box({-0.13f, -0.22f, 0.17f}, {0.25f, 0.19f, 0.33f}, kCargo);
    mesh.box({0.29f, -0.14f, 0.17f}, {0.53f, 0.19f, 0.30f}, kCargo);
}

void raft(ModelMeshBuilder& mesh) {
    for (int i = -2; i <= 2; ++i) {
        const float y = static_cast<float>(i) * 0.13f;
        const float end = 0.77f - 0.04f * static_cast<float>(std::abs(i));
        mesh.box({-end, y - 0.063f, 0.0f}, {end, y + 0.063f, 0.105f}, kDeck);
    }
    for (const float x : {-0.45f, 0.43f}) {
        mesh.box({x - 0.055f, -0.34f, 0.098f}, {x + 0.055f, 0.34f, 0.17f}, kHull);
    }
    mesh.box({-0.21f, -0.13f, 0.10f}, {0.19f, 0.20f, 0.34f}, kCargo);
}

}  // namespace

VesselLayout layout_river_vessels(const RiverMesh& mesh, std::span<const mapdata::River> rivers) {
    VesselLayout out;
    out.points.reserve(mesh.vertices.size() / 2);
    for (const RiverMesh::Strip& strip : mesh.strips) {
        const auto first = static_cast<std::uint32_t>(out.points.size());
        for (std::size_t v = strip.first_vertex; v < strip.end_vertex; v += 2) {
            out.points.push_back(mesh.vertices[v]);
        }
        const auto last = static_cast<std::uint32_t>(out.points.size() - 1);
        core::Pcg32 random(core::fnv1a64(rivers[strip.river].key), 0);
        std::uint32_t start = first;
        for (std::uint32_t end = first + 1; end <= last; ++end) {
            const RiverVertex& a = out.points[start];
            const RiverVertex& b = out.points[end];
            const bool broad = a.half_width >= kBroadHalfWidth;
            const float spacing = broad ? 18.0f : 26.0f;
            const bool widens = !broad && b.half_width >= kBroadHalfWidth;
            if (widens || b.along - a.along >= spacing || end == last) {
                add_site(out, start, end, random);
                start = end;
            }
        }
    }
    return out;
}

VesselMeshes build_vessel_meshes() {
    VesselMeshes out;
    const std::array kinds = {boat, barge, raft};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        ModelMeshBuilder mesh(out.vertices, out.indices);
        kinds[i](mesh);
        out.meshes[i] = mesh.finish();
    }
    return out;
}

}  // namespace pat::engine
