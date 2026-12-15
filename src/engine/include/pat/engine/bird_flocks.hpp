#pragma once

#include "pat/engine/model_mesh.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/mapdata/map_places.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::engine {

struct MistSite;

enum class BirdKind : std::uint8_t { Crow, Crane, Goose, Count };
inline constexpr std::size_t kBirdKindCount = static_cast<std::size_t>(BirdKind::Count);
inline constexpr std::size_t kMaxBirdInstances = 512;

struct BirdFlock {
    Vec3 centre;
    std::array<Vec3, 6> path;  ///< Closed drift route, in world texels.
    float radius = 0.0f;
    float phase = 0.0f;
    float period_s = 1.0f;
    std::uint32_t seed = 0;
    std::uint32_t size = 0;
};

struct BirdFlockLayout {
    std::vector<BirdFlock> towns;
    std::vector<BirdFlock> water;
};

[[nodiscard]] BirdFlockLayout layout_bird_flocks(const mapdata::MapData& map,
                                                 const TerrainGeometry& geometry,
                                                 std::span<const mapdata::SettlementSite> settlements,
                                                 std::span<const MistSite> water);

// Two float4 instance attributes of vs_bird in terrain.hlsl.
struct BirdInstance {
    Vec3 position;
    float scale = 0.0f;
    float heading_x = 1.0f;
    float heading_y = 0.0f;
    float wing_sine = 0.0f;
    float kind = 0.0f;
};
static_assert(sizeof(BirdInstance) == 32);

/// Uses the map's seasonal palette factors and the explicit frame time. Packs one seasonal species;
/// frustum/size culling happens per flock, and the total submitted count is capped at kMaxBirdInstances.
[[nodiscard]] BirdKind place_birds(const BirdFlockLayout& layout,
                                   const Frustum& frustum,
                                   Vec3 eye,
                                   float pixels_per_unit_at_1,
                                   float winter,
                                   float autumn,
                                   float strength,
                                   float time_s,
                                   std::vector<BirdInstance>& instances);

struct BirdMeshes {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<ModelMeshRange, kBirdKindCount> ranges{};
};

[[nodiscard]] BirdMeshes build_bird_meshes();

}  // namespace pat::engine
