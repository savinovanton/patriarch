#pragma once

#include "pat/engine/model_mesh.hpp"
#include "pat/engine/river_mesh.hpp"

#include <array>

namespace pat::engine {

enum class VesselKind : std::uint32_t { Boat, Barge, Raft };
inline constexpr std::size_t kVesselKindCount = 3;

/// One stretch of an A10 river, with one vessel cycling through it. Matches VesselSite in terrain.hlsl.
struct VesselSite {
    std::uint32_t first;
    std::uint32_t last;
    VesselKind kind;
    float seed;
    float lane;  ///< Signed fraction of river half width.
    float phase;
    float speed;  ///< Texels downstream per frame second.
    float min_half_width;
    float x;
    float y;
    float radius;  ///< Bound of the whole stretch in the xy plane, for early distance culling.
    float reserved = 0.0f;
    [[nodiscard]] bool operator==(const VesselSite&) const = default;
};
static_assert(sizeof(VesselSite) == 48, "VesselSite must match terrain.hlsl");

struct VesselLayout {
    std::vector<RiverVertex> points;  ///< Only the centreline samples, one per vertex pair.
    std::vector<VesselSite> sites;
    std::array<std::uint32_t, kVesselKindCount> per_kind{};
};

[[nodiscard]] VesselLayout layout_river_vessels(const RiverMesh& mesh,
                                                std::span<const mapdata::River> rivers);

struct VesselMeshes {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<ModelMeshRange, kVesselKindCount> meshes{};
};

/// The waterline is at z = 0, the bow points along +x, and all models fit in a unit XY circle.
[[nodiscard]] VesselMeshes build_vessel_meshes();

}  // namespace pat::engine
