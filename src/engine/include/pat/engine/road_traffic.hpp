#pragma once

#include "pat/engine/model_mesh.hpp"
#include "pat/mapdata/roads.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace pat::engine {

enum class RoadTrafficKind : std::uint32_t { Cart, Sleigh, Pedestrians, Herd };
inline constexpr std::size_t kRoadTrafficKindCount = 4;
inline constexpr std::size_t kMaxRoadTrafficInstances = 1024;

struct RoadTrafficPoint {
    float x;
    float y;
    float along;  ///< Distance along the shared road-ribbon centreline, in texels.
    float reserved = 0.0f;
    [[nodiscard]] bool operator==(const RoadTrafficPoint&) const = default;
};
static_assert(sizeof(RoadTrafficPoint) == 16, "RoadTrafficPoint must match terrain.hlsl");

/// One instance follows this part of a checked road. Cart sites select cart or sleigh at draw time.
struct RoadTrafficSite {
    std::uint32_t first;
    std::uint32_t last;
    RoadTrafficKind kind;
    float seed;
    float phase;  ///< Fraction of an out-and-back cycle.
    float speed;  ///< Texels per second.
    float scale;
    float reserved = 0.0f;
    float x;
    float y;
    float radius;  ///< Bound of the section in the xy plane.
    float reserved_tail = 0.0f;
    [[nodiscard]] bool operator==(const RoadTrafficSite&) const = default;
};
static_assert(sizeof(RoadTrafficSite) == 48, "RoadTrafficSite must match terrain.hlsl");

struct RoadTrafficLayout {
    std::vector<RoadTrafficPoint> points;
    std::vector<RoadTrafficSite> sites;
    std::array<std::uint32_t, kRoadTrafficKindCount> capacities{};
};

/// Derived presentation data. A bounded set of sites is shared by all camera views.
[[nodiscard]] RoadTrafficLayout layout_road_traffic(std::span<const mapdata::RoadPolyline> roads,
                                                    std::span<const mapdata::SettlementSite> settlements);

struct RoadTrafficMeshes {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<ModelMeshRange, kRoadTrafficKindCount> meshes{};
};

/// The wheels, runners and feet rest at z = 0. The travelling direction is +x.
[[nodiscard]] RoadTrafficMeshes build_road_traffic_meshes();

}  // namespace pat::engine
