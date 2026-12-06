#pragma once

#include "pat/engine/model_mesh.hpp"
#include "pat/engine/river_mesh.hpp"
#include "pat/mapdata/map_data.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Chimney smoke and mist over water (E5-A12, docs/dev/map-art-direction.md section 18): the CPU side. No
// graphics API here.
//
// Both effects are soft camera-near puffs drawn as alpha blended quads from one pool of instances with the
// same indirect-draw chain as the trees and buildings (d3d11::InstancedModels, one mesh: a unit quad). Two
// compute passes append to the pool every frame: cs_smoke walks the building sites of the settlements (A11)
// and lets the lit izbas puff out of their chimneys; cs_mist walks the mist sites built here (river banks
// and lake shores) and lays flat patches over the water. Everything is a function of the site and the time,
// so a frame is the same on every machine; no sorting (the puffs are faint and additive-ish), no state.

namespace pat::engine {

/// One place where mist may lie: a patch along a river or on a lake shore. Must match MistSite in
/// terrain.hlsl (32 bytes).
struct MistSite {
    float x = 0.0f;  ///< Texels.
    float y = 0.0f;
    float tx = 1.0f;  ///< Unit direction the patch is stretched along (the river's flow, a lake: by seed).
    float ty = 0.0f;
    float length = 4.0f;  ///< Half length of the patch, texels.
    float seed = 0.0f;    ///< 0..1.
    float kind = 0.0f;    ///< 0 = river, 1 = lake shore.
    float width = 1.0f;   ///< 0..1 how wide the water is: small streams give fainter mist.
};
static_assert(sizeof(MistSite) == 32, "MistSite must match terrain.hlsl");

/// The most mist sites kept (the layout thins itself evenly beyond this).
inline constexpr std::size_t kMaxMistSites = 12288;
/// Distance between mist patches along a river, texels.
inline constexpr float kMistSpacing = 6.0f;
/// Step of the scan along a lake shore, texels.
inline constexpr int kLakeShoreStep = 8;

/// Mist sites along the rivers (one per kMistSpacing of the river's length, from the ribbon vertices) and
/// around the lakes of a map with a water mask. The same input gives the same sites bit for bit.
[[nodiscard]] std::vector<MistSite> layout_mist_sites(const mapdata::MapData& map,
                                                      std::span<const RiverVertex> rivers);

/// A unit quad (x, y in -1..1, z = 0); the vertex shader turns it into a billboard (smoke) or a flat patch
/// (mist).
struct PuffMesh {
    std::array<ModelVertex, 4> vertices;
    std::array<std::uint16_t, 6> indices;
    ModelMeshRange range;
};
[[nodiscard]] PuffMesh build_puff_mesh();

// Look [предл.]. The shaders mirror these numbers (cs_smoke, cs_mist in terrain.hlsl).
/// Smoke is gone where a texel is smaller than kSmokeFadePixels on screen and full from kSmokeFullPixels.
inline constexpr float kSmokeFadePixels = 3.0f;
inline constexpr float kSmokeFullPixels = 6.0f;
inline constexpr float kMistFadePixels = 1.0f;
inline constexpr float kMistFullPixels = 2.5f;
/// Puffs per lit chimney and seconds one puff lives.
inline constexpr int kPuffsPerChimney = 3;
inline constexpr float kSmokePeriodSeconds = 6.0f;
/// Share of the izbas that smoke by settlement rank (mapdata::SettlementRank), times smoke_density.
inline constexpr std::array<float, 5> kSmokeRankFactor = {0.85f, 0.95f, 1.0f, 1.1f, 1.2f};

/// 0..1 smoothstep of the texel size on screen between the fade and the full size (0 = nothing drawn).
[[nodiscard]] float puff_distance_fade(float texel_pixels, float fade_pixels, float full_pixels) noexcept;

/// Share of the chimneys that smoke: about a third in summer (cooking only), nearly all in winter.
/// `winter` 0..1.
[[nodiscard]] float smoke_density(float winter) noexcept;

/// Strength of the mist 0..1 from the height of the sun above the horizon (degrees; the time of day and the
/// season of the date both show in it): strongest with the sun low (morning, evening) and faint at night,
/// none at noon in summer; weaker over frozen rivers in winter and a little stronger in autumn.
[[nodiscard]] float mist_strength(float sun_elevation_deg, float winter, float autumn) noexcept;

}  // namespace pat::engine
