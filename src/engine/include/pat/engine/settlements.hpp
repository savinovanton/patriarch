#pragma once

#include "pat/engine/forest.hpp"
#include "pat/engine/model_mesh.hpp"
#include "pat/engine/river_mesh.hpp"
#include "pat/mapdata/city_landmarks.hpp"
#include "pat/mapdata/map_data.hpp"
#include "pat/mapdata/map_places.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Settlements (E5-A11, docs/dev/map-art-direction.md section 17): the CPU side of the town and village
// models. No graphics API here - everything is testable without a GPU.
//
// Every settlement of the map (mapdata::SettlementSite: a position and a rank) is laid out once into
// buildings (layout_settlements): the rank decides what stands there - a brick kremlin with cathedrals and a
// bell tower for the capital, a wooden kremlin with a stone cathedral for a town, a palisade with towers for
// an ostrog, izbas along a few streets with a wooden church and a windmill for a sloboda - and a few hamlets
// of izbas are added around. The seed of the settlement (a hash of its province key) varies the plan, the
// sizes and the colours of the domes. Local terrain and rank vary the timber architecture, and eligible
// mill sites can use the riverbank instead of the windmill plot.
//
// The buildings are procedural low-poly models (build_settlement_meshes, the shared ModelMeshBuilder of the
// trees) drawn with the instancing of the forest: a compute pass culls the static list of building sites
// against the frustum and their size on screen, picks one detail level and appends instances per
// mesh; one indirect draw per mesh. Far away, where the buildings would be a few pixels high, each settlement
// is a marker of constant size on screen instead.

namespace pat::engine {

enum class BuildingKind : std::uint8_t {
    Izba = 0,       ///< Log house with a gable roof and a chimney.
    TentChurch,     ///< Wooden church with an octagonal tent roof.
    Church,         ///< Whitewashed stone church with one onion dome and a small belfry.
    Cathedral,      ///< Five-domed stone cathedral.
    BellTower,      ///< Tall octagonal bell tower with a gilded dome.
    Windmill,       ///< Post mill with four sails.
    StoneWall,      ///< One segment of a brick kremlin wall (unit length along x, stretched by the site).
    StoneTower,     ///< Brick kremlin tower with a green tent roof.
    Palisade,       ///< One segment of a wooden wall (unit length along x).
    WoodTower,      ///< Wooden tower with a tent roof.
    Outskirts,      ///< Terrain-following field strips, fence, haystack and garden trees.
    Watermill,      ///< Bank-side mill with an exposed paddle wheel.
    RaisedIzba,     ///< Timber house over a raised undercroft.
    WoodChapel,     ///< Small log church with a steep gabled roof and cupola.
    TownCathedral,  ///< Three-domed stone cathedral of a provincial town.
    Count
};
inline constexpr std::size_t kBuildingKindCount = static_cast<std::size_t>(BuildingKind::Count);
/// Level 0 is the full model, level 1 the simple one for buildings a few pixels high.
inline constexpr std::size_t kBuildingLodCount = 2;
/// The far marker of a settlement, a mesh of its own after the buildings.
inline constexpr std::size_t kMarkerMesh = kBuildingKindCount * kBuildingLodCount;
/// Building meshes (kind * kBuildingLodCount + level) and the marker.
inline constexpr std::size_t kSettlementMeshCount = kMarkerMesh + 1;
/// The nine close models follow the compact atlas and its marker. Keep SettlementConstants in sync.
inline constexpr std::size_t kSettlementDrawCount = kSettlementMeshCount + 9;
/// BuildingSite::kind of a marker.
inline constexpr float kMarkerKind = static_cast<float>(kBuildingKindCount);

/// ModelVertex::part of the building models; must match the colours in terrain.hlsl.
enum class BuildingMaterial : std::uint8_t {
    Log = 0,    ///< Weathered log walls.
    Roof,       ///< Plank roofs (snow in winter).
    Whitewash,  ///< Whitewashed stone.
    Brick,      ///< Red brick of the capital's kremlin, chimneys.
    GreenRoof,  ///< Painted iron roofs and tents of the stone buildings (snow in winter).
    Dome,       ///< Onion domes: gold, blue, green or silver by the building's seed.
    Gold,       ///< Crosses and the gilded main domes.
    Canvas,     ///< Windmill sails.
    Ink,        ///< The far marker.
    Field,      ///< A9 crop palette.
    Hay,
    Orchard,
    Fence,
    Window,  ///< Recessed windows and doorways.
    Trim,    ///< Light timber surrounds and cut ends.
    Count
};

/// Height of the full model of every kind at size 1, texels (the top of the cross, the tip of a sail).
inline constexpr std::array<float, kBuildingKindCount> kBuildingHeights = {
    1.0f,   // Izba
    3.75f,  // TentChurch
    3.3f,   // Church
    4.35f,  // Cathedral
    6.1f,   // BellTower
    1.85f,  // Windmill
    0.85f,  // StoneWall
    2.7f,   // StoneTower
    0.68f,  // Palisade
    2.2f,   // WoodTower
    1.4f,   // Outskirts
    1.4f,   // Watermill
    1.0f,   // RaisedIzba
    2.4f,   // WoodChapel
    4.35f,  // TownCathedral
};

struct SettlementMeshes {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint16_t> indices;
    std::vector<ModelMeshRange> meshes = std::vector<ModelMeshRange>(kSettlementMeshCount);
};

/// The compact models, marker and optional close models in one vertex and one index buffer. Model
/// space: texels at size 1, z up from the ground; walls and towers reach below it (they stand on slopes).
[[nodiscard]] SettlementMeshes build_settlement_meshes(bool include_detail = false);

/// Shared by the reference CPU selection and the constants for GPU placement. Zero disables the extra LOD.
struct BuildingDetail {
    std::size_t mesh = 0;
    float min_pixels = 0.0f;
};
[[nodiscard]] BuildingDetail building_detail(BuildingKind kind) noexcept;

/// Procedural architecture, independent of named cities (landmark data belongs to E36-T12).
enum class CitySilhouetteStyle : std::uint8_t { Masonry, TentRoof, Timber };

struct CitySilhouetteDesc {
    /// Capital: five cathedral domes; town: three; other ranks: one (full LOD).
    mapdata::SettlementRank rank = mapdata::SettlementRank::Capital;
    CitySilhouetteStyle style = CitySilhouetteStyle::Masonry;
    std::uint64_t seed = 0;
    /// Bounded generation: 1..8 merlons per edge, 6..12 sides on the main onion dome.
    std::uint32_t wall_merlons = 3;
    std::uint32_t dome_sides = 10;
    /// Clamped to 0.65..1; non-finite values use 1. Heights remain within kBuildingHeights.
    float tower_height = 1.0f;
    float church_width = 1.0f;
};

/// Entire reusable atlas, including both LODs and the far marker. Bounded variants fit 4096 vertices
/// and 4096 triangles (152 KiB at most).
inline constexpr std::size_t kCitySilhouetteMaxVertices = 4096;
inline constexpr std::size_t kCitySilhouetteMaxTriangles = 4096;
/// Reuses the A11 building generators and layout/instancing contract; no map, assets or sim state needed.
/// The same descriptor yields identical vertices, normals, materials, indices and mesh ranges.
[[nodiscard]] SettlementMeshes build_city_silhouette(const CitySilhouetteDesc& desc);

/// One building (or the marker of a settlement) on the map, as the placement pass reads it. Must match
/// BuildingSite in terrain.hlsl (32 bytes).
struct BuildingSite {
    float x = 0.0f;  ///< Foot of the building, texels.
    float y = 0.0f;
    float turn = 0.0f;  ///< Rotation about z, radians: model x turned from east towards south.
    float size = 1.0f;  ///< Uniform scale of the model.
    /// Extra scale along the model's x (wall segments); for a marker: the height of the settlement's tallest
    /// building, texels.
    float length = 1.0f;
    float seed = 0.0f;  ///< 0..1 colour seed, encoded as -1 - seed for limewashed masonry.
    float kind = 0.0f;  ///< BuildingKind, or kMarkerKind.
    float rank = 0.0f;  ///< mapdata::SettlementRank of the settlement.
};
static_assert(sizeof(BuildingSite) == 32, "BuildingSite must match terrain.hlsl");

/// Where the forest must give way to a settlement (no trees inside the circle).
struct SettlementClearing {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 0.0f;
};

struct SettlementLayout {
    std::vector<BuildingSite> sites;  ///< Buildings/marker followed by outskirts, in settlement order.
    std::vector<SettlementClearing>
        clearings;                ///< Settlement/hamlet circles and localized outskirts footprints.
    std::size_t settlements = 0;  ///< Settlements laid out (input sites that stand on land).
    std::size_t hamlets = 0;      ///< Hamlets added around them.
    /// Sites of each BuildingKind (the marker last): the most instances a mesh of that kind can get.
    std::array<std::uint32_t, kBuildingKindCount + 1> per_kind{};
    struct DatedRange {
        std::int32_t visible_from = 0;
        std::size_t end = 0;
        SettlementClearing clearing{};
    };
    /// Dated standalone landmarks follow the permanent sites, in ascending date order.
    std::size_t permanent_sites = 0;
    std::vector<DatedRange> dated_ranges;
};

/// Building-site prefix visible on a Julian calendar day.
[[nodiscard]] std::size_t visible_settlement_sites(std::size_t permanent_sites,
                                                   std::span<const SettlementLayout::DatedRange> ranges,
                                                   std::int32_t day);

/// Lays the settlements out into buildings (see the top of the file). A building whose foot is not on land
/// of the map, or that would stand in a river ribbon, is left out; a hamlet must lie on land of its own
/// province, away from other settlements. The same input gives the same layout bit for bit.
[[nodiscard]] SettlementLayout layout_settlements(std::span<const mapdata::SettlementSite> settlements,
                                                  const mapdata::MapData& map,
                                                  std::span<const RiverVertex> rivers,
                                                  std::span<const mapdata::CityLandmark> landmarks = {});

/// Removes the trees (conifer, birch and bog, not the farmland) from the cells of the forest texture whose
/// centre lies inside a clearing, so no tree grows through a house.
void clear_forest(ForestTexture& texture, std::span<const SettlementClearing> clearings);

/// One affected row of the vegetation atlas, applied in order and undone in reverse when time rewinds.
struct DatedForestRow {
    std::size_t end = 0;  ///< Visible site count that enables this clearing.
    std::uint32_t x = 0, y = 0;
    std::vector<std::uint32_t> before, after;
};

/// Builds only the rows touched by dated settlements. The supplied atlas retains its initial state.
[[nodiscard]] std::vector<DatedForestRow>
dated_forest_rows(ForestTexture& texture, std::span<const SettlementLayout::DatedRange> ranges);

// Look on screen [предл.]: sizes for the screen like the trees, not for life (a texel is about a kilometre).
inline constexpr float kOutskirtsLookHeight = 6.0f;
inline constexpr float kBuildingFadePixels = 3.0f;  ///< Default lower limit on projected building height.
/// Pass the same roof and silhouette cutovers to the GPU placement and its CPU reference.
inline constexpr float kHouseFadeStart = 0.30f * kBuildingFadePixels;
inline constexpr float kHouseFadeWidth = 0.40f * kBuildingFadePixels;
[[nodiscard]] constexpr bool settlement_house_model(BuildingKind kind) noexcept {
    return kind == BuildingKind::Izba || kind == BuildingKind::RaisedIzba;
}
/// A tall spire must not retire the city's silhouette before the roofs emerge. Zero keeps the skyline.
[[nodiscard]] constexpr float marker_height_limit(mapdata::SettlementRank rank) noexcept {
    return rank == mapdata::SettlementRank::Town || rank == mapdata::SettlementRank::Capital ? 2.0f : 0.0f;
}
inline constexpr float kBuildingLodPixels = 16.0f;  ///< Below this height the simple model is drawn.
/// Height of the marker on screen by mapdata::SettlementRank (a village has none).
inline constexpr std::array<float, mapdata::kSettlementRankCount> kMarkerPixels = {
    0.0f, 7.0f, 9.0f, 11.0f, 15.0f};
/// Markers thin out on the overview: a rank's marker is gone where a texel is smaller than this on screen
/// (pixels; 0 = always drawn).
inline constexpr std::array<float, mapdata::kSettlementRankCount> kMarkerMinTexelPixels = {
    0.0f, 0.6f, 0.35f, 0.35f, 0.0f};

/// What the placement pass draws for one site (mirrors cs_settlements in terrain.hlsl).
struct SiteLook {
    float scale = 0.0f;  ///< 0 = not drawn; for a building the shrink near the fade distance, for a marker
                         ///< its world height.
    std::size_t mesh = 0;
};
/// `pixels_per_unit_at_1` as from pixels_per_unit (forest.hpp); `distance` from the eye to the site.
/// Pass the same detail flag as build_settlement_meshes. Custom city silhouettes use the compact set.
[[nodiscard]] SiteLook site_look(const BuildingSite& site,
                                 float distance,
                                 float pixels_per_unit_at_1,
                                 bool include_detail = false) noexcept;

}  // namespace pat::engine
