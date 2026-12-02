#pragma once

#include "pat/engine/math.hpp"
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
// the same in every frame and on every machine, without any per-tree state. Trees are drawn with procedural
// models (build_tree_meshes: spruce, pine, birch; a full model near the camera and a simpler one further
// away) and shrink away at the distance where they would be a few pixels high; beyond it the terrain shader
// paints the forest as a colour ("cap"), so there is no seam.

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

/// Must match TreeVertexIn in terrain.hlsl (32 bytes). Model space: z up from 0 (ground) to 1 (top), x and y
/// around the trunk, all in units of the tree height.
struct TreeVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float nx = 0.0f;  ///< Unit normal.
    float ny = 0.0f;
    float nz = 1.0f;
    float crown = 0.0f;  ///< 0 = trunk, 1 = crown (colour, snow on the crown in winter).
    float shade = 1.0f;  ///< Self-shading 0..1: the inside and the lower edge of the crown are darker.
};
static_assert(sizeof(TreeVertex) == 32, "TreeVertex must match TreeVertexIn in terrain.hlsl");

struct TreeMeshRange {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;  ///< Triangle list.
    std::int32_t base_vertex = 0;   ///< Indices are relative to it.
};

struct TreeMeshes {
    std::vector<TreeVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::array<TreeMeshRange, kTreeMeshCount> meshes{};
};

/// The low-poly models of all kinds and levels in one vertex and one index buffer.
[[nodiscard]] TreeMeshes build_tree_meshes();

/// Size of TreeInstance in terrain.hlsl (written by the compute pass, read by the tree vertex shader).
inline constexpr std::size_t kTreeInstanceBytes = 32;

inline constexpr float kForestTileTexels = 32.0f;  ///< Edge of a forest tile.
inline constexpr std::uint32_t kForestSlotsPerTile =
    48;  ///< Candidate places per tile edge (2/3 texel apart).
/// Most trees a tile can hold (a tile fully covered by forest), the target of #456: <= 3000.
inline constexpr std::uint32_t kMaxTreesPerTile = kForestSlotsPerTile * kForestSlotsPerTile;
inline constexpr std::size_t kMaxForestTiles = 256;  ///< Tiles per frame (nearest first).
/// Instances per mesh and frame; beyond it trees are dropped (a far tile in a dense taiga at most).
inline constexpr std::uint32_t kTreeCapacityPerMesh = 65536;

// Look of the forest [предл.]: sized for the screen like the rivers and fields, not for life (one texel of
// the real map is about a kilometre).
inline constexpr float kTreeHeightTexels = 1.3f;  ///< Height of an average tree.
inline constexpr float kTreeFadePixels = 5.0f;    ///< Trees are gone where they would be this high on screen.
inline constexpr float kTreeLodPixels = 22.0f;    ///< Below this height the simple model is drawn.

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
/// `range_scale` (MapStyle::forest_range) moves all three: 1 = default, below 1 fewer trees (quality
/// presets).
[[nodiscard]] ForestRange forest_range(float pixels_per_unit_at_1, float range_scale) noexcept;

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
