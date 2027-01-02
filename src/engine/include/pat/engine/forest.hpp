#pragma once

#include "pat/engine/math.hpp"
#include "pat/engine/model_mesh.hpp"
#include "pat/engine/river_mesh.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/mapdata/map_data.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Forest (E5-A8, docs/dev/map-art-direction.md section 14): the CPU side of the tree instancing. No graphics
// API here - everything is testable without a GPU.
//
// The map is cut into tiles of kForestTileTexels; every frame the tiles around the camera that the frustum
// sees are selected (select_forest_tiles) and a compute pass (cs_trees in terrain.hlsl) visits a fixed grid
// of candidate places in each: a hash of the global candidate cell jitters the place and decides, against the
// densities of the vegetation layer (A7), whether a tree stands there and of which kind - so the forest is
// anchored to the map without any per-tree state. Every candidate fits through the full draw radius,
// even in a forest of a single species. At the outer edge the canopy takes over from the models.

namespace pat::engine {

enum class TreeKind : std::uint8_t {
    Spruce = 0,  ///< Dark, narrow, three tiers.
    Pine,        ///< Bare trunk, round crown; also the sparse stunted trees of bogs.
    Birch,       ///< White trunk, light crown (golden in autumn, bare in winter).
    Count
};

inline constexpr std::size_t kTreeKindCount = static_cast<std::size_t>(TreeKind::Count);
/// Level 0 is the full model, level 1 the simple one for trees a few tens of pixels high.
inline constexpr std::size_t kTreeLodCount = 2;
/// One mesh per kind and level: index kind * kTreeLodCount + level.
inline constexpr std::size_t kTreeMeshCount = kTreeKindCount * kTreeLodCount;
/// Extra close meshes follow the unchanged base meshes: kTreeMeshCount + kind.
inline constexpr std::size_t kTreeDrawCount = kTreeMeshCount + kTreeKindCount;

/// The shared model vertex (model_mesh.hpp). For trees: z up from 0 (ground) to 1 (top), x and y around the
/// trunk, all in units of the tree height; `part` 0 = trunk, 1 = crown (colour, snow on the crown in winter).
using TreeVertex = ModelVertex;
using TreeMeshRange = ModelMeshRange;

struct TreeMeshes {
    std::vector<TreeVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<TreeMeshRange, kTreeDrawCount> meshes{};
};

/// The low-poly models of all kinds and levels in one vertex and one index buffer.
[[nodiscard]] TreeMeshes build_tree_meshes();

inline constexpr int kCanopyTextureSize = 128;
/// Seamless RGBA8 canopy. RG encodes fine slopes, B the crown height, A the height of crown groups.
[[nodiscard]] std::vector<std::uint32_t> build_canopy_texture();

inline constexpr int kWoodlandTextureSize = 512;
/// County-scale stands, tiled and mip-filtered. RG = spruce and birch heights, BA = coverage.
[[nodiscard]] std::vector<std::uint32_t> build_woodland_texture();

/// Size of TreeInstance in terrain.hlsl (written by the compute pass, read by the tree vertex shader).
inline constexpr std::size_t kTreeInstanceBytes = 16;

inline constexpr float kForestTileTexels = 32.0f;  ///< Edge of a forest tile.
inline constexpr std::uint32_t kForestSlotsPerTile =
    48;  ///< Candidate places per tile edge (2/3 texel apart).
/// Most trees a tile can hold (a tile fully covered by forest), the target of #456: <= 3000.
inline constexpr std::uint32_t kMaxTreesPerTile = kForestSlotsPerTile * kForestSlotsPerTile;
inline constexpr std::size_t kMaxForestTiles = 256;  ///< Tiles per frame (nearest first).
/// A sphere of radius seven tiles fits inside the tile budget regardless of camera angle.
inline constexpr int kForestRadiusTiles = 7;
inline constexpr float kForestMaxRange = kForestRadiusTiles * kForestTileTexels;
static_assert((2 * kForestRadiusTiles + 1) * (2 * kForestRadiusTiles + 1) <= kMaxForestTiles);

inline constexpr float kForestMaxLod = 54.0f;
inline constexpr float kTreeLodVariation = 0.08f;
inline constexpr float kTreeHeightVariation = 0.25f;

/// Share the existing instance budget according to the maximum footprint of each level.
inline constexpr std::uint32_t kTreeInstanceBudget = 18 * 1024 * 1024 / kTreeInstanceBytes;
[[nodiscard]] constexpr std::array<std::uint32_t, kTreeDrawCount> tree_mesh_capacities(bool locked) noexcept {
    // Worst case for each species: every cell in the disk, including those touching its rim.
    constexpr std::uint32_t close = 10240;
    constexpr std::uint32_t full = 25088;
    constexpr std::uint32_t simple = kTreeInstanceBudget / kTreeKindCount - close - full;
    std::array<std::uint32_t, kTreeDrawCount> capacities{};
    for (std::size_t kind = 0; kind < kTreeKindCount; ++kind) {
        capacities[kind * kTreeLodCount] = full;
        capacities[kind * kTreeLodCount + 1] = simple;
        capacities[kTreeMeshCount + kind] = close;
    }
    if (locked) {
        // A fixed shot can draw every candidate from the complete footprint, even with one species.
        capacities.fill(static_cast<std::uint32_t>(kMaxForestTiles * kMaxTreesPerTile));
    }
    return capacities;
}

// Look of the forest [предл.]: sized for the screen like the rivers and fields, not for life (one texel of
// the real map is about a kilometre).
inline constexpr float kTreeHeightTexels = 1.3f;  ///< Height of an average tree.
inline constexpr float kTreeFadePixels = 5.0f;    ///< Trees are gone where they would be this high on screen.
inline constexpr float kTreeDetailPixels = 44.0f;  ///< Above this height the close model is drawn.
inline constexpr float kTreeLodPixels = 22.0f;     ///< Below this height the simple model is drawn.

/// The vegetation layer as the renderer's forest texture: one RGBA8 texel per vegetation cell (red in the
/// lowest byte): r = conifer, g = birch, b = bog, a = farmland density. Trees and the forest colour stay off
/// the river ribbons: the cells under a ribbon (its half width plus a margin) have no forest or bog. Empty
/// when the map has no vegetation layer.
struct ForestTexture {
    std::uint32_t width = 0;   ///< Cells.
    std::uint32_t height = 0;  ///< Cells.
    std::uint32_t cell = 1;    ///< Texels per cell edge (2^shift).
    std::vector<std::uint32_t> texels;
    [[nodiscard]] bool empty() const noexcept { return texels.empty(); }
};
[[nodiscard]] ForestTexture build_forest_texture(const mapdata::MapData& map,
                                                 std::span<const RiverVertex> river_vertices);

/// Screen pixels covered by one world unit at a view distance of 1 (the vertical focal length of the
/// projection in pixels), from a perspective view-projection matrix and the height of the target.
[[nodiscard]] float pixels_per_unit(const Mat4& view_proj, float target_height_px) noexcept;

/// Distances from the eye where the forest changes its look.
struct ForestRange {
    float lod = 0.0f;   ///< Beyond it the simple models.
    float fade = 0.0f;  ///< Beyond it trees start to shrink away and the forest colour takes over.
    float end = 0.0f;   ///< Beyond it no trees.
};
/// `range_scale` (MapStyle::forest_range) scales the projected-size thresholds within the tile budget.
/// A locked shot uses the full per-mesh allocation and can keep more detailed models.
[[nodiscard]] ForestRange
forest_range(float pixels_per_unit_at_1, float range_scale, bool locked = false) noexcept;

struct ForestTile {
    std::int32_t x = 0;  ///< Tile column; the tile covers texels [x, x + 1) * kForestTileTexels.
    std::int32_t y = 0;  ///< Tile row.
    [[nodiscard]] bool operator==(const ForestTile&) const = default;
};

/// Tiles of the map within `max_distance` of the eye (3D distance to the tile box from the ground to the
/// highest relief) that the frustum sees, nearest first (ties by row, then column), at most kMaxForestTiles.
/// `out` is cleared first.
void select_forest_tiles(const TerrainGeometry& geometry,
                         Vec3 eye,
                         const Frustum& frustum,
                         float max_distance,
                         std::vector<ForestTile>& out);

}  // namespace pat::engine
