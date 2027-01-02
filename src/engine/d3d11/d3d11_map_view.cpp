#include "d3d11_map_view.hpp"

#include "pat/core/log.hpp"
#include "pat/engine/bird_flocks.hpp"
#include "pat/engine/camera.hpp"
#include "pat/engine/forest.hpp"
#include "pat/engine/ground_material.hpp"
#include "pat/engine/image_file.hpp"
#include "pat/engine/river_mesh.hpp"
#include "pat/engine/river_vessels.hpp"
#include "pat/engine/road_traffic.hpp"
#include "pat/engine/settlement_ground.hpp"
#include "pat/engine/settlements.hpp"
#include "pat/engine/sky.hpp"
#include "pat/engine/smoke_mist.hpp"
#include "pat/mapdata/map_validate.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

#include "d3d11_instanced_models.hpp"

// Defined in the generated embedded_shaders.cpp (the contents of shaders/terrain.hlsl).
namespace pat::engine::embedded {
extern const char* const kTerrainHlsl;
}

namespace pat::engine {

namespace {

using namespace d3d11;

constexpr const char* kTerrainShaderFile = "terrain.hlsl";
constexpr std::size_t kMaxNodes = 4096;
// terrain.hlsl stores two ranks per word and one prefix counter per mesh in each 8x8 group.
static_assert(kTreeDrawCount == 9 && kMaxForestTiles <= 256);
constexpr UINT kTreeGroupsPerTileEdge = (kForestSlotsPerTile + 7U) / 8U;
constexpr UINT kTreeWorkWords = static_cast<UINT>(kMaxForestTiles) * kTreeGroupsPerTileEdge *
                                kTreeGroupsPerTileEdge * (32U + static_cast<UINT>(kTreeDrawCount));
constexpr UINT kTreeWorkBytes = kTreeWorkWords * static_cast<UINT>(sizeof(std::uint32_t));
constexpr std::size_t kMaxLevels = 16;
constexpr std::uint32_t kPaletteWidth = 256;
constexpr UINT kTerrainSrvCount = 7;  // t0..t6 of terrain.hlsl
constexpr UINT kTreeSrvSlot = 7;      // t7: the model instances (E5-A8 trees, E5-A11 buildings)
constexpr UINT kSiteSrvSlot = 8;      // t8: the building sites of the settlements (E5-A11)
constexpr UINT kMistSrvSlot = 9;      // t9: the mist sites (E5-A12)
constexpr UINT kCanopySrvSlot = 10;   // t10: small tiling crown relief (E36-T10)
// t11..t14 are reserved for vessels and road traffic in the compute passes.
constexpr UINT kGroundMaterialSlot = 15;
constexpr UINT kGroundPagesSlot = 16;
constexpr UINT kGroundAtlasSlot = 17;
constexpr UINT kDeskSlot = 18;
constexpr UINT kWoodlandSlot = 19;
constexpr UINT kMapSrvCount = kWoodlandSlot + 1;

// Must match FrameConstants in terrain.hlsl (all members are float4-aligned).
struct FrameCB {
    float view_proj[16];
    float eye_zoom[4];
    float map_info[4];
    float select_info[4];
    float lod_ranges[kMaxLevels];
    float patch_info[4];   // x = cells per patch edge, y = maximum canopy height
    float sun_dir[4];      // xyz = unit vector towards the sun (x east, y south, z up)
    float light_info[4];   // x = shadow strength, y = shadow steps, z = haze, w = longest shadow in texels
    float sun_color[4];    // rgb = sunlight colour times intensity
    float ambient_mul[4];  // rgb = multiplier of the day ambient light
    float haze_color[4];   // rgb = colour of the haze
    float style_info[4];   // x = winter palette, y = grading strength, z = vignette, w = painted borders
    float view_info[4];    // x, y = target size in pixels, z, w = their reciprocals
    float season_info[4];  // x = autumn tint, y = capture DOF, z = cloud height, w = layer fade
    float paint_info[4];   // x = painterly strength, y, z = wind direction (unit, x east, y south), w = focus
                           // distance
    float farm_info[4];    // x = farmland strips strength
    float water_info[4];   // x = 1 when the water comes from the water texture (map with a water mask, #801),
                           // y = rivers and ice strength (E5-A10)
    float forest_info[4];  // x = forest strength (E5-A8), y = trees start to shrink, z = trees gone, w =
                           // vegetation bound
    float motion_info[4];  // xy = sway coefficients, z = cloud shadow strength, w = cloud drift in texels
    float forest_uv[4];    // xy = texel to vegetation uv, z = distance of the simple tree models, w = far
                           // forest strength
    float road_info[4];    // x = strength, y = detail range, z = crossing strength
    float backdrop_info[4];  // x = 1 when background polities are set (E5-A15), y = first palette row of them
    std::uint32_t precipitation_grid[4];  // side, x stride, kind, day seed
    float weather_strength;
    float scenery_anchor[3];  // fixed model LOD reference in a close shot
    float ground_info[4];     // tile size, samples per texel, page side, pages per row
    float ground_uv[4];       // xy = reciprocal atlas dimensions, z = town strength, w = locked LOD
    float desk_info[4];       // enabled, plane z, world units per repeat, original sky enabled
};
static_assert(sizeof(FrameCB) % 16 == 0, "constant buffers are 16-byte aligned");

struct MaterialCB {
    float colors[16][4];
};

// Must match ForestConstants in terrain.hlsl (E5-A8).
struct ForestCB {
    float frustum[6][4];
    float grid[4];  // x = tile edge, y = candidate places per edge, z = tree height, w = height variation
    float lod[4];   // tile count, detail distance ratio, first detail mesh, LOD variation
    float tiles[kMaxForestTiles][4];
    float regions[kTreeDrawCount][4];  // x = first instance, y = capacity
};
static_assert(sizeof(ForestCB) % 16 == 0, "constant buffers are 16-byte aligned");

// All varying inputs of cs_trees, including sun_shadow. The effective eye, projection and
// range determine the frustum and ordered tile list. Vegetation edits invalidate the key.
// Wind, clouds and the remaining palette parameters are applied by the draw shaders.
struct ForestPlacementKey {
    std::array<float, 16> view_proj;
    std::array<float, 3> eye;
    std::array<float, 3> range;  // fade, end, mesh transition
    std::array<float, 4> sun_dir;
    std::array<float, 4> shadows;  // strength, steps, reach, winter

    [[nodiscard]] bool operator==(const ForestPlacementKey&) const = default;
};

// Must match SettlementConstants in terrain.hlsl (E5-A11).
struct SettlementCB {
    float frustum[6][4];
    float info[4];   // x = site count, y = pixels per texel at distance 1, z = strength
    float lod[4];    // xy = model fade/LOD pixels, zw = shadow fade/full pixels
    float house[4];  // xy = projected roof fade start/width, zw = settlement rank bounds
    float heights[kBuildingKindCount][4];  // x = height, yz = close mesh/threshold, w = residential model
    float marker[mapdata::kSettlementRankCount]
                [4];                         // x = marker pixels, y = least texel pixels, z = skyline cap
    float regions[kSettlementDrawCount][4];  // x = first instance, y = capacity
};
static_assert(sizeof(SettlementCB) % 16 == 0, "constant buffers are 16-byte aligned");

// Must match PuffConstants in terrain.hlsl (E5-A12).
struct PuffCB {
    float frustum[6][4];
    float
        info[4];  // x = building site count, y = pixels per texel at distance 1, z = smoke, w = mist strength
    float misc[4];  // x = share of chimneys that smoke, y = mist site count, z = pool capacity, w = capture
};
static_assert(sizeof(PuffCB) % 16 == 0, "constant buffers are 16-byte aligned");

// Must match VesselConstants in terrain.hlsl (E36-T08).
constexpr UINT kVesselSiteSrvSlot = 11;
constexpr UINT kVesselPointSrvSlot = 12;
constexpr UINT kVesselCbSlot = 6;

struct VesselCB {
    float frustum[6][4];
    float info[4];                       // x = site count, y = pixels per texel at distance 1, z = strength
    float regions[kVesselKindCount][4];  // x = first instance of the kind
};
static_assert(sizeof(VesselCB) % 16 == 0, "constant buffers are 16-byte aligned");

// Must match RoadTrafficConstants in terrain.hlsl (E36-T14).
constexpr UINT kRoadTrafficSiteSrvSlot = kVesselPointSrvSlot + 1;
constexpr UINT kRoadTrafficPointSrvSlot = kRoadTrafficSiteSrvSlot + 1;
constexpr UINT kRoadTrafficCbSlot = 7;

struct RoadTrafficCB {
    float frustum[6][4];
    std::array<std::uint32_t, kRoadTrafficKindCount> offsets;
    std::array<std::uint32_t, kRoadTrafficKindCount> capacities;
    float info[4];  // x = site count, y = pixels per texel at distance one, z = traffic strength
};
static_assert(sizeof(RoadTrafficCB) == 144, "RoadTrafficConstants must match terrain.hlsl");

// Must match SkyConstants in terrain.hlsl (E5-A5).
struct SkyCB {
    float inv_view_proj[16];
    float sky_high[4];  // rgb = sky above the horizon
    float sky_gold[4];  // rgb = gold clouds, a = strength
};
static_assert(sizeof(SkyCB) % 16 == 0, "constant buffers are 16-byte aligned");

// Surface colours of the Material enum (mapdata/map_data.hpp), linear-ish painterly values.
constexpr std::array<std::array<float, 3>, mapdata::kMaterialCount> kMaterialColors = {{
    {0.04f, 0.12f, 0.26f},  // DeepWater
    {0.17f, 0.36f, 0.50f},  // ShallowWater
    {0.80f, 0.74f, 0.55f},  // Beach
    {0.48f, 0.60f, 0.30f},  // Plains
    {0.68f, 0.64f, 0.36f},  // Steppe
    {0.17f, 0.36f, 0.19f},  // Forest
    {0.50f, 0.44f, 0.30f},  // Hills
    {0.50f, 0.47f, 0.44f},  // Rock
    {0.94f, 0.95f, 0.98f},  // Snow
    {0.62f, 0.66f, 0.58f},  // Tundra
}};

std::uint32_t hash_id(std::uint32_t id, std::uint32_t salt) {
    std::uint32_t h = id * 0x9E3779B1U + salt * 0x85EBCA6BU;
    h ^= h >> 15U;
    h *= 0x2C1B3C6DU;
    h ^= h >> 12U;
    h *= 0x297A2D39U;
    h ^= h >> 15U;
    return h;
}

void write_frustum_planes(const Frustum& frustum, float (&planes)[6][4]) {
    for (std::size_t i = 0; i < frustum.planes.size(); ++i) {
        planes[i][0] = frustum.planes[i].x;
        planes[i][1] = frustum.planes[i].y;
        planes[i][2] = frustum.planes[i].z;
        planes[i][3] = frustum.planes[i].w;
    }
}

/// Distance from the eye to the ground (sea level) under the centre of the screen: the point the camera looks
/// at stays sharp, and capture depth of field softens what lies far behind it. Very large when the centre
/// of the screen is above the horizon.
float focus_distance(const MapFrame& frame) {
    constexpr float kNoFocus = 1.0e9f;
    Vec3 origin;
    Vec3 direction;
    if (!make_pick_ray(frame.view_proj, 0.5f, 0.5f, 1.0f, 1.0f, origin, direction) ||
        direction.z > -1.0e-4f) {
        return kNoFocus;
    }
    const Vec3 ground = origin + direction * (-origin.z / direction.z);
    return std::max(length(ground - frame.eye), 1.0f);
}

std::uint32_t pack_rgba(float r, float g, float b) {
    const auto q = [](float c) {
        return static_cast<std::uint32_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f));
    };
    return q(r) | (q(g) << 8U) | (q(b) << 16U) | (255U << 24U);  // R8G8B8A8_UNORM, little endian
}

/// Palette for one map mode: RGBA8 texels indexed by province id (id % 256, id / 256).
std::vector<std::uint32_t> build_palette(const mapdata::MapData& map, MapMode mode, std::uint32_t rows) {
    std::vector<std::uint32_t> pal(static_cast<std::size_t>(kPaletteWidth) * rows,
                                   pack_rgba(0.5f, 0.5f, 0.5f));
    for (const mapdata::Province& p : map.province_list) {
        std::uint32_t c = 0;
        switch (mode) {
            case MapMode::Owners: {
                const std::uint32_t rgb = p.color_rgb;
                c = pack_rgba(static_cast<float>((rgb >> 16U) & 0xFFU) / 255.0f,
                              static_cast<float>((rgb >> 8U) & 0xFFU) / 255.0f,
                              static_cast<float>(rgb & 0xFFU) / 255.0f);
                break;
            }
            case MapMode::Mood: {
                // Stand-in for a simulation value in [0, 1]: red (bad) through yellow to green (good).
                const float v = static_cast<float>(hash_id(p.id, 7U) % 1000U) / 999.0f;
                const float r = v < 0.5f ? 0.85f : 0.85f - (v - 0.5f) * 1.2f;
                const float g = v < 0.5f ? 0.25f + v * 1.1f : 0.80f;
                c = pack_rgba(r, g, 0.22f);
                break;
            }
            case MapMode::Random: {
                const std::uint32_t h = hash_id(p.id, 99U);
                c = pack_rgba(static_cast<float>(h & 0xFFU) / 255.0f,
                              static_cast<float>((h >> 8U) & 0xFFU) / 255.0f,
                              static_cast<float>((h >> 16U) & 0xFFU) / 255.0f);
                break;
            }
            default:
                c = pack_rgba(0.5f, 0.5f, 0.5f);
                break;
        }
        pal[p.id] = c;
    }
    return pal;
}

class D3D11MapView final : public IMapView {
public:
    D3D11MapView(const D3D11Shared& shared, const mapdata::MapData& map, const MapViewDesc& desc)
        : shared_(shared), map_(&map), desc_(desc),
          geometry_(TerrainGeometry::from_map(map, desc.relief_fraction)),
          source_(shared.shader_dir, kTerrainShaderFile, embedded::kTerrainHlsl) {}

    [[nodiscard]] core::Result<void> init() {
        if (auto r = create_textures(); !r) {
            return r;
        }
        if (auto r = create_mesh(); !r) {
            return r;
        }
        {
            const RiverMesh rivers = build_river_mesh(desc_.rivers);
            if (auto r = create_vessels(layout_river_vessels(rivers, desc_.rivers)); !r) {
                return r;
            }
            desc_.rivers = {};  // not kept: the caller's storage may go away after the view is created
            if (auto r = create_ribbon(rivers, river_); !r) {
                return r;
            }
            // Settlements first: the forest gives way to them.
            if (auto r = create_ribbon(build_road_mesh(desc_.roads), road_); !r) {
                return r;
            }
            if (auto r = create_ribbon(build_road_crossing_mesh(desc_.roads), road_crossing_); !r) {
                return r;
            }
            if (auto r = create_road_traffic(layout_road_traffic(desc_.roads, desc_.settlements)); !r) {
                return r;
            }
            desc_.roads = {};
            SettlementLayout layout =
                layout_settlements(desc_.settlements, *map_, rivers.vertices, desc_.landmarks);
            const std::vector<MistSite> mist = layout_mist_sites(*map_, rivers.vertices);
            bird_flocks_ = layout_bird_flocks(*map_, geometry_, desc_.settlements, mist);
            desc_.settlements = {};  // not kept, like the rivers
            desc_.landmarks = {};
            if (auto r = create_birds(); !r) {
                return r;
            }
            if (auto r = create_settlements(layout); !r) {
                return r;
            }
            permanent_site_count_ = layout.permanent_sites;
            dated_site_ranges_ = std::move(layout.dated_ranges);
            if (auto r = create_forest(rivers, layout.clearings); !r) {
                return r;
            }
            if (auto r = create_puffs(layout, mist); !r) {
                return r;
            }
        }
        if (auto r = create_state(); !r) {
            return r;
        }
        if (auto r = build_shaders(); !r) {
            return r;
        }
        return core::Result<void>::ok();
    }

    void set_mode(MapMode mode) override {
        if (mode == mode_ && palette_valid_) {
            return;
        }
        mode_ = mode;
        upload_palette(palettes_[static_cast<std::size_t>(mode)]);
        palette_valid_ = true;
    }

    void set_palette(MapMode mode, std::span<const std::uint32_t> colors) override {
        const auto idx = static_cast<std::size_t>(mode);
        if (idx >= palettes_.size()) {
            return;
        }
        std::vector<std::uint32_t>& pal = palettes_[idx];
        const std::size_t n = std::min(colors.size(), pal.size());
        std::copy_n(colors.begin(), n, pal.begin());
        if (mode == mode_ && palette_valid_) {
            upload_palette(pal);
        }
    }
    [[nodiscard]] MapMode mode() const override { return mode_; }

    void set_backdrop(std::span<const std::uint32_t> colors) override {
        // The rows after the mode palette (palette_rows_ .. 2 * palette_rows_ - 1) of the same texture.
        std::vector<std::uint32_t> rows(static_cast<std::size_t>(kPaletteWidth) * palette_rows_, 0U);
        const std::size_t n = std::min(colors.size(), rows.size());
        std::copy_n(colors.begin(), n, rows.begin());
        backdrop_on_ = std::any_of(rows.begin(), rows.end(), [](std::uint32_t c) { return (c >> 24U) != 0; });
        D3D11_BOX box{0, palette_rows_, 0, kPaletteWidth, 2U * palette_rows_, 1};
        shared_.context->UpdateSubresource(palette_tex_.Get(), 0, &box, rows.data(), kPaletteWidth * 4U, 0);
    }

    void draw(const MapFrame& frame) override {
        auto* ctx = shared_.context.Get();

        // Select and upload the visible nodes.
        const Frustum frustum = Frustum::from_view_proj(frame.view_proj);
        select_terrain_nodes(geometry_, frame.eye, &frustum, desc_.lod, nodes_);
        if (nodes_.size() > kMaxNodes) {
            nodes_.resize(kMaxNodes);
        }
        last_nodes_ = nodes_.size();
        if (nodes_.empty() && !desk_srv_) {
            return;
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(instance_vb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return;
        }
        auto* inst = static_cast<float*>(mapped.pData);
        for (const TerrainNode& n : nodes_) {
            inst[0] = n.x;
            inst[1] = n.y;
            inst[2] = n.size;
            inst[3] = static_cast<float>(n.level);
            inst += 4;
        }
        ctx->Unmap(instance_vb_.Get(), 0);

        FrameCB cb{};
        cb.desk_info[0] = desk_srv_ ? 1.0f : 0.0f;
        const float sheet_span = std::min(geometry_.width, geometry_.height);
        cb.desk_info[1] = -std::max(0.35f, sheet_span * 0.0016f);
        cb.desk_info[2] = std::max(32.0f, sheet_span * 0.42f);
        cb.desk_info[3] = frame.light.sky ? 1.0f : 0.0f;
        std::memcpy(cb.view_proj, frame.view_proj.data(), sizeof(cb.view_proj));
        cb.eye_zoom[0] = frame.eye.x;
        cb.eye_zoom[1] = frame.eye.y;
        cb.eye_zoom[2] = frame.eye.z;
        cb.eye_zoom[3] = frame.zoom_fraction;
        cb.map_info[0] = geometry_.width;
        cb.map_info[1] = geometry_.height;
        cb.map_info[2] = geometry_.relief;
        cb.map_info[3] = static_cast<float>(geometry_.sea_level) / 65535.0f;
        cb.select_info[0] = static_cast<float>(frame.hovered);
        cb.select_info[1] = static_cast<float>(frame.selected);
        cb.select_info[2] = mode_ == MapMode::Terrain ? 0.0f : 1.0f;
        cb.select_info[3] = frame.time_s;
        for (std::size_t l = 0; l < kMaxLevels; ++l) {
            cb.lod_ranges[l] = l <= static_cast<std::size_t>(geometry_.max_level)
                                   ? lod_range(geometry_, static_cast<int>(l), desc_.lod)
                                   : 1.0f;
        }
        cb.patch_info[0] = static_cast<float>(geometry_.patch_cells);
        {
            constexpr float kDegToRad = 3.14159265f / 180.0f;
            const float az = frame.light.sun_azimuth_deg * kDegToRad;
            const float el_deg = std::clamp(frame.light.sun_elevation_deg, -30.0f, 89.0f);
            const float el = el_deg * kDegToRad;
            const SkyColors sky = sky_colors(el_deg);
            for (std::size_t i = 0; i < 3; ++i) {
                cb.sun_color[i] = sky.sun[i] * frame.light.sun_intensity;
                cb.ambient_mul[i] = sky.ambient_mul[i];
                cb.haze_color[i] = frame.light.custom_haze ? frame.light.haze_rgb[i] : sky.haze[i];
            }
            cb.sun_color[3] = frame.light.sky ? 1.0f : 0.0f;
            cb.sun_dir[0] = std::cos(el) * std::sin(az);
            cb.sun_dir[1] = -std::cos(el) * std::cos(az);
            cb.sun_dir[2] = std::sin(el);
            cb.light_info[0] = std::clamp(frame.light.shadow_strength, 0.0f, 1.0f);
            cb.light_info[1] = static_cast<float>(std::clamp(frame.light.shadow_steps, 0, 64));
            cb.light_info[2] = std::max(frame.light.haze, 0.0f);
            // A shadow cannot be longer than the relief divided by the slope of the sun's rays.
            cb.light_info[3] =
                std::min(geometry_.relief / std::max(std::sin(el), 0.15f), 0.2f * geometry_.width);
            if (el_deg <= 1.0f) {
                cb.light_info[1] = 0.0f;  // no shadows without sunlight
            }
        }
        cb.style_info[0] = std::clamp(frame.style.winter, 0.0f, 1.0f);
        cb.style_info[1] = std::clamp(frame.style.grade, 0.0f, 1.0f);
        cb.style_info[2] = std::clamp(frame.style.vignette, 0.0f, 1.0f);
        cb.style_info[3] = frame.style.borders ? 1.0f : 0.0f;
        cb.season_info[0] = std::clamp(frame.style.autumn, 0.0f, 1.0f);
        cb.season_info[1] = std::clamp(frame.style.capture_dof, 0.0f, 1.0f);
        {
            constexpr float kDegToRad = 3.14159265f / 180.0f;
            const float wind = frame.style.wind_azimuth_deg * kDegToRad;
            cb.paint_info[0] = std::clamp(frame.style.painterly, 0.0f, 1.0f);
            cb.paint_info[1] = std::sin(wind);
            cb.paint_info[2] = -std::cos(wind);
        }
        if (cb.season_info[1] > 0.0f) {
            cb.paint_info[3] = focus_distance(frame);
        }
        cb.farm_info[0] = std::clamp(frame.style.farmland, 0.0f, 1.0f);
        cb.water_info[0] = water_srv_ ? 1.0f : 0.0f;
        cb.backdrop_info[0] = backdrop_on_ ? 1.0f : 0.0f;
        cb.backdrop_info[1] = static_cast<float>(palette_rows_);
        const PrecipitationGrid precipitation =
            precipitation_grid(frame.precipitation_kind, frame.style.half_precipitation_density);
        cb.precipitation_grid[0] = PrecipitationGrid::kSide;
        cb.precipitation_grid[1] = precipitation.x_stride;
        cb.precipitation_grid[2] = static_cast<std::uint32_t>(frame.precipitation_kind);
        cb.precipitation_grid[3] = static_cast<std::uint32_t>(frame.weather_day);
        cb.weather_strength = std::clamp(frame.style.precipitation, 0.0f, 1.0f);
        const bool locked = desc_.lock_scenery && frame.capture_mode && frame.scenery_eye.has_value();
        const Vec3 scenery_eye = locked ? *frame.scenery_eye : frame.eye;
        cb.scenery_anchor[0] = scenery_eye.x;
        cb.scenery_anchor[1] = scenery_eye.y;
        cb.scenery_anchor[2] = scenery_eye.z;
        cb.ground_uv[3] = locked ? 1.0f : 0.0f;
        const float town_strength = std::clamp(frame.style.settlements, 0.0f, 1.0f);
        cb.ground_info[0] = static_cast<float>(kGroundTile);
        cb.ground_info[1] = static_cast<float>(kGroundSamples);
        cb.ground_info[2] = static_cast<float>(kGroundPage);
        if (ground_atlas_srv_) {
            cb.ground_info[3] = static_cast<float>(ground_width_ / kGroundPage);
            cb.ground_uv[0] = 1.0f / static_cast<float>(ground_width_);
            cb.ground_uv[1] = 1.0f / static_cast<float>(ground_height_);
            cb.ground_uv[2] = town_strength;
        }
        cb.road_info[0] = std::clamp(frame.style.roads, 0.0f, 1.0f);
        cb.road_info[1] = std::max(frame.style.detail_range, 0.01f);
        cb.road_info[2] = std::clamp(frame.style.road_crossings, 0.0f, 1.0f);
        if (cb.sun_dir[2] > 0.0f) {
            constexpr float kCloudTexelsPerSecond = 4.0f;
            cb.motion_info[2] = std::clamp(frame.style.clouds, 0.0f, 1.0f);
            cb.motion_info[3] = frame.time_s * kCloudTexelsPerSecond;
            // World-space height clears the entire relief. Flying below the layer leaves
            // only its moving shadows, so the player never zooms through a sheet of fog.
            const float layer = geometry_.relief * (1.0f - cb.map_info[3]) + 8.0f;
            cb.season_info[2] = layer;
            cb.season_info[3] = smoothstep(36.0f, 138.0f, frame.eye.z - layer);
        }
        cb.water_info[1] = std::clamp(frame.style.rivers, 0.0f, 1.0f);
        {
            const bool known = shared_.target_size != nullptr;
            const float w = known ? static_cast<float>(std::max(shared_.target_size->w, 1)) : 1.0f;
            const float h = known ? static_cast<float>(std::max(shared_.target_size->h, 1)) : 1.0f;
            cb.view_info[0] = w;
            cb.view_info[1] = h;
            cb.view_info[2] = 1.0f / w;
            cb.view_info[3] = 1.0f / h;
        }
        // Forest (E5-A8): ranges from the projection, tiles around the camera.
        forest_tiles_.clear();
        if (vegetation_srv_) {
            const float strength = std::clamp(frame.style.forest, 0.0f, 1.0f);
            const ForestRange range = forest_range(
                pixels_per_unit(frame.view_proj, cb.view_info[1]), frame.style.forest_range, locked);
            cb.farm_info[1] = 1.0f;  // farmland strips take the farmland density (A9)
            cb.forest_info[0] = strength;
            cb.forest_info[1] = range.fade;
            cb.forest_info[2] = range.end;
            cb.forest_info[3] = 1.0f;
            cb.forest_uv[0] = forest_uv_scale_[0];
            cb.forest_uv[1] = forest_uv_scale_[1];
            cb.forest_uv[2] = range.lod;
            cb.forest_uv[3] = strength > 0.0f ? std::clamp(frame.style.far_forest, 0.0f, 1.0f) : 0.0f;
            cb.patch_info[1] = kTreeHeightTexels;
            if (strength > 0.0f) {
                select_forest_tiles(geometry_, scenery_eye, frustum, range.end, forest_tiles_);
            }
        }
        last_forest_tiles_ = forest_tiles_.size();
        if (last_forest_tiles_ > 0 && frame.style.wind > 0.0f) {
            // The tree vertex shader already needs sin/cos of the seed angle. Combine them with these
            // coefficients to get sin(time phase + seed angle) without another per-vertex trig calculation.
            constexpr float kSwayRadiansPerSecond = 1.65f;
            constexpr float kSwayHeightFraction = 0.12f;
            const float amplitude = kSwayHeightFraction * std::clamp(frame.style.wind, 0.0f, 1.0f);
            const float phase = frame.time_s * kSwayRadiansPerSecond;
            cb.motion_info[0] = amplitude * std::sin(phase);
            cb.motion_info[1] = amplitude * std::cos(phase);
        }

        if (SUCCEEDED(ctx->Map(frame_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &cb, sizeof(cb));
            ctx->Unmap(frame_cb_.Get(), 0);
        }

        UINT bird_count = 0;
        BirdKind bird_kind = BirdKind::Crow;
        if (birds_.ready() && frame.style.birds > 0.0f) {
            // Complete the CPU placement and upload before submitting the map passes.
            const float pixels = pixels_per_unit(frame.view_proj, cb.view_info[1]) * frame.style.detail_range;
            bird_kind = place_birds(bird_flocks_,
                                    frustum,
                                    frame.eye,
                                    pixels,
                                    cb.style_info[0],
                                    cb.season_info[0],
                                    frame.style.birds,
                                    frame.time_s,
                                    bird_instances_);
            bird_count = birds_.upload_cpu(ctx, std::as_bytes(std::span(bird_instances_)));
        }

        const auto visible_sites =
            visible_settlement_sites(permanent_site_count_, dated_site_ranges_, frame.weather_day);
        update_dated_clearings(ctx, visible_sites);

        // Pipeline state for the terrain pass.
        ID3D11Buffer* vbs[2] = {grid_vb_.Get(), instance_vb_.Get()};
        const UINT strides[2] = {sizeof(float) * 2, sizeof(float) * 4};
        const UINT offsets[2] = {0, 0};
        ctx->IASetInputLayout(shaders_.layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetVertexBuffers(0, 2, vbs, strides, offsets);
        ctx->IASetIndexBuffer(index_buffer_.Get(), DXGI_FORMAT_R16_UINT, 0);
        ctx->VSSetShader(shaders_.vs.Get(), nullptr, 0);
        ctx->PSSetShader(shaders_.ps.Get(), nullptr, 0);
        ID3D11Buffer* cbs[2] = {frame_cb_.Get(), material_cb_.Get()};
        ctx->VSSetConstantBuffers(0, 2, cbs);
        ctx->PSSetConstantBuffers(0, 2, cbs);
        ID3D11ShaderResourceView* srvs[kMapSrvCount] = {height_srv_.Get(),
                                                        normal_srv_.Get(),
                                                        province_srv_.Get(),
                                                        material_srv_.Get(),
                                                        palette_srv_.Get(),
                                                        water_srv_.Get(),
                                                        vegetation_srv_.Get()};
        const bool canopy = cb.forest_uv[3] > 0.0f;
        srvs[kCanopySrvSlot] = canopy ? canopy_srv_.Get() : nullptr;
        srvs[kWoodlandSlot] = canopy ? woodland_srv_.Get() : nullptr;
        srvs[kGroundMaterialSlot] = ground_material_srv_.Get();
        srvs[kGroundPagesSlot] = ground_pages_srv_.Get();
        srvs[kGroundAtlasSlot] = ground_atlas_srv_.Get();
        srvs[kDeskSlot] = desk_srv_.Get();
        ctx->VSSetShaderResources(0, kCanopySrvSlot + 1, srvs);
        ctx->PSSetShaderResources(0, kMapSrvCount, srvs);
        ID3D11SamplerState* samplers[2] = {sampler_.Get(), detail_sampler_.Get()};
        ctx->VSSetSamplers(0, 2, samplers);
        ctx->PSSetSamplers(0, 2, samplers);
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
        ctx->RSSetState(raster_.Get());

        ctx->DrawIndexedInstanced(index_count_, static_cast<UINT>(nodes_.size()), 0, 0, 0);

        if (road_.count > 0 && cb.road_info[0] > 0.0f) {
            draw_ribbon(ctx, road_, shaders_.road_vs.Get(), shaders_.road_ps.Get());
        }
        if (!forest_tiles_.empty() && shaders_.tree_cs) {
            draw_forest(cb, frustum, ctx, srvs);
        }

        last_settlement_draw_ = town_strength > 0.0f && visible_sites > 0 && shaders_.building_cs;
        if (last_settlement_draw_) {
            draw_settlements(frame, frustum, town_strength, visible_sites, ctx, srvs);
        }

        if (river_.count > 0 && cb.water_info[1] > 0.0f) {
            draw_ribbon(ctx, river_, shaders_.river_vs.Get(), shaders_.river_ps.Get());
            if (road_crossing_.count > 0 && cb.road_info[0] > 0.0f && cb.road_info[2] > 0.0f) {
                draw_ribbon(ctx, road_crossing_, shaders_.road_vs.Get(), shaders_.road_crossing_ps.Get());
            }
            if (vessels_.ready() && frame.style.vessels > 0.0f && cb.style_info[0] < 0.50f) {
                draw_vessels(frame, frustum, ctx, srvs);
            }
        }
        const float road_traffic_strength =
            std::clamp(frame.style.road_traffic, 0.0f, 1.0f) * cb.road_info[0];
        if (road_traffic_.ready() && road_traffic_strength > 0.0f) {
            draw_road_traffic(frame, frustum, road_traffic_strength, ctx, srvs);
        }

        if (bird_count > 0) {
            birds_.draw_cpu(ctx,
                            shaders_.bird_layout.Get(),
                            shaders_.bird_vs.Get(),
                            shaders_.bird_ps.Get(),
                            static_cast<std::size_t>(bird_kind),
                            bird_count);
        }

        if (frame.light.sky || desk_srv_) {
            draw_sky(frame, ctx);
        }

        // After the sky: the puffs are blended over whatever is behind them, the sky included.
        if (puffs_.ready() && (frame.style.smoke > 0.0f || frame.style.mist > 0.0f)) {
            draw_puffs(frame, frustum, visible_sites, ctx, srvs);
        }
        const bool draw_clouds = cb.motion_info[2] > 0.0f && cb.season_info[3] > 0.0f;
        if (draw_clouds || cb.weather_strength > 0.0f) {
            draw_weather(ctx, draw_clouds, cb.weather_strength > 0.0f ? precipitation.instance_count() : 0u);
        }

        // Leave no terrain resources bound (the quad pass and later passes expect a clean slate).
        ID3D11ShaderResourceView* none[kMapSrvCount] = {};
        ctx->VSSetShaderResources(0, kCanopySrvSlot + 1, none);
        ctx->PSSetShaderResources(0, kMapSrvCount, none);
        if (shared_.invalidate_pipeline != nullptr) {
            *shared_.invalidate_pipeline = true;
        }
    }

    [[nodiscard]] const TerrainGeometry& geometry() const override { return geometry_; }
    [[nodiscard]] std::size_t last_node_count() const override { return last_nodes_; }
    [[nodiscard]] std::size_t last_forest_tile_count() const override { return last_forest_tiles_; }
    [[nodiscard]] std::size_t last_tree_count() const override {
        if (last_forest_tiles_ == 0 || !trees_.ready()) {
            return 0;
        }
        return trees_.instance_count(shared_.context.Get());
    }
    [[nodiscard]] std::size_t settlement_site_count() const override { return site_count_; }
    [[nodiscard]] std::size_t last_building_count() const override {
        if (!last_settlement_draw_ || !buildings_.ready()) {
            return 0;
        }
        return buildings_.instance_count(shared_.context.Get());
    }

    bool reload_shaders_if_changed() override {
        if (!source_.changed()) {
            return false;
        }
        PAT_LOG_INFO(kLogCat, "shader source changed, recompiling '{}'", kTerrainShaderFile);
        auto r = build_shaders();
        if (!r) {
            PAT_LOG_ERROR(
                kLogCat, "terrain shader reload failed, keeping the previous one:\n{}", r.error().message);
            return false;
        }
        return true;
    }

private:
    struct ShaderSet {
        ComPtr<ID3D11VertexShader> vs;
        ComPtr<ID3D11PixelShader> ps;
        ComPtr<ID3D11InputLayout> layout;
        ComPtr<ID3D11VertexShader> sky_vs;
        ComPtr<ID3D11PixelShader> sky_ps;
        ComPtr<ID3D11VertexShader> cloud_vs;
        ComPtr<ID3D11PixelShader> cloud_ps;
        ComPtr<ID3D11VertexShader> river_vs;
        ComPtr<ID3D11PixelShader> river_ps;
        ComPtr<ID3D11InputLayout> river_layout;
        ComPtr<ID3D11ComputeShader> vessel_cs;
        ComPtr<ID3D11VertexShader> vessel_vs;
        ComPtr<ID3D11PixelShader> vessel_ps;
        ComPtr<ID3D11InputLayout> vessel_layout;
        ComPtr<ID3D11VertexShader> road_vs;
        ComPtr<ID3D11PixelShader> road_ps;
        ComPtr<ID3D11PixelShader> road_crossing_ps;
        ComPtr<ID3D11ComputeShader> road_traffic_cs;
        ComPtr<ID3D11VertexShader> road_traffic_vs;
        ComPtr<ID3D11PixelShader> road_traffic_ps;
        ComPtr<ID3D11InputLayout> road_traffic_layout;
        ComPtr<ID3D11ComputeShader> tree_cs;
        ComPtr<ID3D11ComputeShader> tree_prefix_cs;
        ComPtr<ID3D11ComputeShader> tree_scatter_cs;
        ComPtr<ID3D11VertexShader> tree_vs;
        ComPtr<ID3D11PixelShader> tree_ps;
        ComPtr<ID3D11InputLayout> tree_layout;
        ComPtr<ID3D11ComputeShader> building_cs;
        ComPtr<ID3D11VertexShader> building_vs;
        ComPtr<ID3D11PixelShader> building_ps;
        ComPtr<ID3D11InputLayout> building_layout;
        ComPtr<ID3D11VertexShader> building_shadow_vs;
        ComPtr<ID3D11VertexShader> tree_shadow_vs;
        ComPtr<ID3D11PixelShader> ground_shadow_ps;
        ComPtr<ID3D11ComputeShader> smoke_cs;
        ComPtr<ID3D11ComputeShader> mist_cs;
        ComPtr<ID3D11VertexShader> puff_vs;
        ComPtr<ID3D11PixelShader> puff_ps;
        ComPtr<ID3D11InputLayout> puff_layout;
        ComPtr<ID3D11VertexShader> bird_vs;
        ComPtr<ID3D11PixelShader> bird_ps;
        ComPtr<ID3D11InputLayout> bird_layout;
        ComPtr<ID3D11VertexShader> precipitation_vs;
        ComPtr<ID3D11PixelShader> precipitation_ps;
    };

    /// River ribbons (E5-A10) over the terrain just drawn: same constants and textures, alpha blended (soft
    /// edges, thin far rivers fade instead of breaking up), depth tested but not written.
    struct RibbonBuffers {
        ComPtr<ID3D11Buffer> vb;
        ComPtr<ID3D11Buffer> ib;
        UINT count = 0;
    };

    void draw_ribbon(ID3D11DeviceContext* ctx,
                     const RibbonBuffers& ribbon,
                     ID3D11VertexShader* vs,
                     ID3D11PixelShader* ps) {
        const UINT stride = sizeof(RiverVertex);
        const UINT offset = 0;
        ID3D11Buffer* vb = ribbon.vb.Get();
        ctx->IASetInputLayout(shaders_.river_layout.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(ribbon.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(blend_alpha_.Get(), blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_test_only_.Get(), 0);
        ctx->DrawIndexed(ribbon.count, 0, 0);
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
    }

    [[nodiscard]] core::Result<void> create_ribbon(const RiverMesh& mesh, RibbonBuffers& ribbon) {
        if (mesh.indices.empty()) {
            return core::Result<void>::ok();
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(mesh.vertices.size() * sizeof(RiverVertex));
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = mesh.vertices.data();
        HRESULT hr = shared_.device->CreateBuffer(&bd, &init, &ribbon.vb);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(58, "ribbon vertex buffer creation failed", hr));
        }
        bd.ByteWidth = static_cast<UINT>(mesh.indices.size() * sizeof(std::uint32_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        init.pSysMem = mesh.indices.data();
        hr = shared_.device->CreateBuffer(&bd, &init, &ribbon.ib);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(59, "ribbon index buffer creation failed", hr));
        }
        ribbon.count = static_cast<UINT>(mesh.indices.size());
        PAT_LOG_INFO(kLogCat,
                     "ribbon: {} vertices, {} triangles ({:.1f} MiB)",
                     mesh.vertices.size(),
                     mesh.indices.size() / 3,
                     static_cast<double>(mesh.vertices.size() * sizeof(RiverVertex) +
                                         mesh.indices.size() * sizeof(std::uint32_t)) /
                         (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    /// Forest resources (E5-A8), only for a map with a vegetation layer: the density texture (rivers and
    /// settlements cleared) and the tree models with their instance regions and indirect draw arguments.
    [[nodiscard]] core::Result<void> create_forest(const RiverMesh& rivers,
                                                   std::span<const SettlementClearing> clearings) {
        ForestTexture tex = build_forest_texture(*map_, rivers.vertices);
        if (tex.empty()) {
            return core::Result<void>::ok();
        }
        clear_forest(tex, clearings);
        dated_rows_ = dated_forest_rows(tex, dated_site_ranges_);
        if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                 tex.texels.data(),
                                                 4,
                                                 vegetation_srv_,
                                                 "vegetation texture creation failed",
                                                 tex.width,
                                                 tex.height,
                                                 false,
                                                 dated_rows_.empty() ? nullptr
                                                                     : std::addressof(vegetation_updates_));
            !r) {
            return r;
        }
        forest_uv_scale_[0] = 1.0f / static_cast<float>(tex.width * tex.cell);
        forest_uv_scale_[1] = 1.0f / static_cast<float>(tex.height * tex.cell);

        const auto canopy = build_canopy_texture();
        if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                 canopy.data(),
                                                 4,
                                                 canopy_srv_,
                                                 "canopy texture creation failed",
                                                 kCanopyTextureSize,
                                                 kCanopyTextureSize,
                                                 true);
            !r) {
            return r;
        }

        const auto woodland = build_woodland_texture();
        if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                 woodland.data(),
                                                 4,
                                                 woodland_srv_,
                                                 "woodland texture creation failed",
                                                 kWoodlandTextureSize,
                                                 kWoodlandTextureSize,
                                                 true);
            !r) {
            return r;
        }

        const TreeMeshes meshes = build_tree_meshes();
        const auto capacities = tree_mesh_capacities(desc_.lock_scenery);
        InstancedModels::Desc models;
        models.vertices = meshes.vertices;
        models.indices = meshes.indices;
        models.meshes = meshes.meshes;
        models.capacities = capacities;
        models.instance_bytes = static_cast<std::uint32_t>(kTreeInstanceBytes);
        models.error_base = 65;
        models.name = "trees";
        if (auto r = trees_.create(shared_.device.Get(), models); !r) {
            return r;
        }
        D3D11_BUFFER_DESC work{};
        work.ByteWidth = kTreeWorkBytes;
        work.Usage = D3D11_USAGE_DEFAULT;
        work.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        work.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        work.StructureByteStride = sizeof(std::uint32_t);
        if (const HRESULT result = shared_.device->CreateBuffer(&work, nullptr, &tree_work_);
            FAILED(result)) {
            return core::Result<void>::err(make_error(70, "tree compaction buffer creation failed", result));
        }
        D3D11_UNORDERED_ACCESS_VIEW_DESC work_view{};
        work_view.Format = DXGI_FORMAT_UNKNOWN;
        work_view.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        work_view.Buffer.NumElements = kTreeWorkWords;
        if (const HRESULT result =
                shared_.device->CreateUnorderedAccessView(tree_work_.Get(), &work_view, &tree_work_uav_);
            FAILED(result)) {
            return core::Result<void>::err(make_error(70, "tree compaction view creation failed", result));
        }
        const D3D11_DRAW_INSTANCED_INDIRECT_ARGS quad{6, 0, 0, 0};
        D3D11_BUFFER_DESC args{};
        args.ByteWidth = sizeof(quad);
        args.Usage = D3D11_USAGE_DEFAULT;
        args.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS;
        const D3D11_SUBRESOURCE_DATA init{&quad, 0, 0};
        if (const HRESULT result = shared_.device->CreateBuffer(&args, &init, &tree_shadow_args_);
            FAILED(result)) {
            return core::Result<void>::err(make_error(70, "tree contact arguments creation failed", result));
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(ForestCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        const HRESULT hr = shared_.device->CreateBuffer(&bd, nullptr, &forest_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(70, "forest constant buffer creation failed", hr));
        }
        PAT_LOG_INFO(kLogCat,
                     "forest: vegetation {}x{} cells, {} tree vertices, {:.1f} MiB",
                     tex.width,
                     tex.height,
                     meshes.vertices.size(),
                     static_cast<double>(tex.texels.size() * 4U + trees_.byte_size() + kTreeWorkBytes) /
                         (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    void begin_ground_shadows(ID3D11DeviceContext* ctx, ID3D11VertexShader* vs) {
        ctx->IASetInputLayout(nullptr);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(shaders_.ground_shadow_ps.Get(), nullptr, 0);
        ctx->OMSetBlendState(blend_alpha_.Get(), nullptr, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_test_only_.Get(), 0);
    }

    void end_ground_shadows(ID3D11DeviceContext* ctx) {
        ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
    }

    void update_dated_clearings(ID3D11DeviceContext* ctx, std::size_t visible_sites) {
        const auto upload_row = [&](const DatedForestRow& row, const std::vector<std::uint32_t>& pixels) {
            const UINT width = static_cast<UINT>(pixels.size());
            const D3D11_BOX box{row.x, row.y, 0, row.x + width, row.y + 1U, 1};
            ctx->UpdateSubresource(vegetation_updates_.Get(), 0, &box, pixels.data(), width * 4U, 0);
            forest_placement_.reset();  // A new or rewound clearing changes placement at a fixed camera.
        };
        // Most frames stay on the same side of all dates and need no updates.
        while (active_rows_ > 0 && dated_rows_[active_rows_ - 1].end > visible_sites) {
            const auto& row = dated_rows_[--active_rows_];
            upload_row(row, row.before);
        }
        while (active_rows_ < dated_rows_.size() && dated_rows_[active_rows_].end <= visible_sites) {
            const auto& row = dated_rows_[active_rows_++];
            upload_row(row, row.after);
        }
    }

    /// Fill the instance regions of the selected tiles and count them into the draw arguments.
    [[nodiscard]] bool place_forest(const Frustum& frustum,
                                    ID3D11DeviceContext* ctx,
                                    ID3D11ShaderResourceView* const* terrain_srvs) {
        ForestCB fc{};
        write_frustum_planes(frustum, fc.frustum);
        fc.grid[0] = kForestTileTexels;
        fc.grid[1] = static_cast<float>(kForestSlotsPerTile);
        fc.grid[2] = kTreeHeightTexels;
        fc.grid[3] = kTreeHeightVariation;
        fc.lod[0] = static_cast<float>(forest_tiles_.size());
        fc.lod[1] = kTreeLodPixels / kTreeDetailPixels;
        fc.lod[2] = static_cast<float>(kTreeMeshCount);
        fc.lod[3] = kTreeLodVariation;
        const auto capacities = tree_mesh_capacities(desc_.lock_scenery);
        const auto offsets = trees_.offsets();
        for (std::size_t m = 0; m < capacities.size(); ++m) {
            fc.regions[m][0] = static_cast<float>(offsets[m]);
            fc.regions[m][1] = static_cast<float>(capacities[m]);
        }
        for (std::size_t i = 0; i < forest_tiles_.size(); ++i) {
            fc.tiles[i][0] = static_cast<float>(forest_tiles_[i].x);
            fc.tiles[i][1] = static_cast<float>(forest_tiles_[i].y);
        }
        if (!upload(ctx, forest_cb_.Get(), &fc, sizeof(fc))) {
            return false;
        }
        trees_.reset(ctx);
        const UINT groups = kTreeGroupsPerTileEdge;
        ID3D11UnorderedAccessView* work = tree_work_uav_.Get();
        // place() binds and clears only u0/u1, leaving this scratch bound for all three passes.
        ctx->CSSetUnorderedAccessViews(2, 1, &work, nullptr);
        // D3D11 orders these UAV accesses between dispatches; no CPU synchronization is needed.
        place(ctx,
              shaders_.tree_cs.Get(),
              forest_cb_.Get(),
              3,
              terrain_srvs,
              nullptr,
              trees_,
              groups,
              groups,
              static_cast<UINT>(forest_tiles_.size()));
        place(ctx,
              shaders_.tree_prefix_cs.Get(),
              forest_cb_.Get(),
              3,
              terrain_srvs,
              nullptr,
              trees_,
              static_cast<UINT>(kTreeDrawCount),
              1,
              1);
        place(ctx,
              shaders_.tree_scatter_cs.Get(),
              forest_cb_.Get(),
              3,
              terrain_srvs,
              nullptr,
              trees_,
              groups,
              groups,
              static_cast<UINT>(forest_tiles_.size()));
        ID3D11UnorderedAccessView* no_work = nullptr;
        ctx->CSSetUnorderedAccessViews(2, 1, &no_work, nullptr);
        return true;
    }

    void draw_forest(const FrameCB& frame,
                     const Frustum& frustum,
                     ID3D11DeviceContext* ctx,
                     ID3D11ShaderResourceView* const* terrain_srvs) {
        // Stable compaction preserves instance order after returning to a camera position.
        // Cache unchanged placement while still animating every draw.
        const ForestPlacementKey key{
            std::to_array(frame.view_proj),
            std::to_array(frame.scenery_anchor),
            {frame.forest_info[1], frame.forest_info[2], frame.forest_uv[2]},
            std::to_array(frame.sun_dir),
            {frame.light_info[0], frame.light_info[1], frame.light_info[3], frame.style_info[0]}};
        if (forest_placement_ != key) {
            if (!place_forest(frustum, ctx, terrain_srvs)) {
                return;
            }
            forest_placement_ = key;
        }

        // Only the three nearby crown models need contact shadows. Reuse their exact GPU placement.
        begin_ground_shadows(ctx, shaders_.tree_shadow_vs.Get());
        trees_.draw_quads(ctx, tree_shadow_args_.Get(), kTreeSrvSlot, kTreeMeshCount);
        end_ground_shadows(ctx);
        // Drawing: the terrain's constants and textures are still bound to the vertex and pixel stages.
        trees_.draw(
            ctx, shaders_.tree_layout.Get(), shaders_.tree_vs.Get(), shaders_.tree_ps.Get(), kTreeSrvSlot);
    }

    [[nodiscard]] static bool
    upload(ID3D11DeviceContext* ctx, ID3D11Buffer* cb, const void* data, std::size_t bytes) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return false;
        }
        std::memcpy(mapped.pData, data, bytes);
        ctx->Unmap(cb, 0);
        return true;
    }

    /// A placement pass of instanced models: the frame constants (b0, b1), the pass constants (b3 trees, b4
    /// settlements), the terrain textures (t0..t6) and an optional input at t8; the instances and the draw
    /// arguments at u0, u1.
    void place(ID3D11DeviceContext* ctx,
               ID3D11ComputeShader* cs,
               ID3D11Buffer* pass_cb,
               UINT pass_slot,
               ID3D11ShaderResourceView* const* terrain_srvs,
               ID3D11ShaderResourceView* input,
               const InstancedModels& models,
               UINT groups_x,
               UINT groups_y,
               UINT groups_z,
               UINT input_slot = kSiteSrvSlot,
               ID3D11ShaderResourceView* input_next = nullptr) {
        ID3D11Buffer* cbs[kRoadTrafficCbSlot + 1] = {frame_cb_.Get(), material_cb_.Get()};
        cbs[pass_slot] = pass_cb;
        ctx->CSSetConstantBuffers(0, pass_slot + 1, cbs);
        ctx->CSSetShaderResources(0, kTerrainSrvCount, terrain_srvs);
        if (input != nullptr) {
            ID3D11ShaderResourceView* inputs[] = {input, input_next};
            ctx->CSSetShaderResources(input_slot, input_next != nullptr ? 2 : 1, inputs);
        }
        ID3D11SamplerState* samplers[1] = {sampler_.Get()};
        ctx->CSSetSamplers(0, 1, samplers);
        ID3D11UnorderedAccessView* uavs[2] = {models.instance_uav(), models.args_uav()};
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->CSSetShader(cs, nullptr, 0);
        ctx->Dispatch(groups_x, groups_y, groups_z);
        ID3D11UnorderedAccessView* no_uavs[2] = {};
        ctx->CSSetUnorderedAccessViews(0, 2, no_uavs, nullptr);
        ID3D11ShaderResourceView* no_srvs[kRoadTrafficPointSrvSlot + 1] = {};
        const UINT srv_count =
            input != nullptr ? input_slot + (input_next != nullptr ? 2 : 1) : kTerrainSrvCount;
        ctx->CSSetShaderResources(0, srv_count, no_srvs);
        ctx->CSSetShader(nullptr, nullptr, 0);
    }

    template <typename Entry>
    HRESULT create_structured_view(std::span<const Entry> entries, ComPtr<ID3D11ShaderResourceView>& view) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(entries.size_bytes());
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = sizeof(Entry);
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = entries.data();
        ComPtr<ID3D11Buffer> buffer;
        const HRESULT hr = shared_.device->CreateBuffer(&bd, &init, &buffer);
        return FAILED(hr) ? hr : shared_.device->CreateShaderResourceView(buffer.Get(), nullptr, &view);
    }

    [[nodiscard]] core::Result<void> create_vessels(const VesselLayout& layout) {
        if (layout.sites.empty()) {
            return core::Result<void>::ok();
        }
        const VesselMeshes meshes = build_vessel_meshes();
        InstancedModels::Desc models;
        models.vertices = meshes.vertices;
        models.indices = meshes.indices;
        models.meshes = meshes.meshes;
        models.capacities = layout.per_kind;
        models.error_base = 114;
        models.name = "river vessels";
        models.keep_statistics = false;
        if (auto r = vessels_.create(shared_.device.Get(), models); !r) {
            return r;
        }
        HRESULT hr = create_structured_view(std::span(layout.sites), vessel_sites_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(119, "river vessel site view creation failed", hr));
        }
        hr = create_structured_view(std::span(layout.points), vessel_points_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(120, "river vessel path view creation failed", hr));
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(VesselCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &vessel_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(
                make_error(121, "river vessel constant buffer creation failed", hr));
        }
        vessel_count_ = static_cast<UINT>(layout.sites.size());
        return core::Result<void>::ok();
    }

    void draw_vessels(const MapFrame& frame,
                      const Frustum& frustum,
                      ID3D11DeviceContext* ctx,
                      ID3D11ShaderResourceView* const* srvs) {
        VesselCB vc{};
        write_frustum_planes(frustum, vc.frustum);
        const float target_h =
            shared_.target_size ? static_cast<float>(std::max(shared_.target_size->h, 1)) : 1.0f;
        vc.info[0] = static_cast<float>(vessel_count_);
        vc.info[1] = pixels_per_unit(frame.view_proj, target_h) * std::max(frame.style.detail_range, 0.0f);
        vc.info[2] = std::clamp(frame.style.vessels, 0.0f, 1.0f) * std::clamp(frame.style.rivers, 0.0f, 1.0f);
        const auto offsets = vessels_.offsets();
        for (std::size_t i = 0; i < offsets.size(); ++i) {
            vc.regions[i][0] = static_cast<float>(offsets[i]);
        }
        if (!upload(ctx, vessel_cb_.Get(), &vc, sizeof(vc))) {
            return;
        }
        vessels_.reset(ctx);
        place(ctx,
              shaders_.vessel_cs.Get(),
              vessel_cb_.Get(),
              kVesselCbSlot,
              srvs,
              vessel_sites_srv_.Get(),
              vessels_,
              (vessel_count_ + 63U) / 64U,
              1,
              1,
              kVesselSiteSrvSlot,
              vessel_points_srv_.Get());
        vessels_.draw(ctx,
                      shaders_.vessel_layout.Get(),
                      shaders_.vessel_vs.Get(),
                      shaders_.vessel_ps.Get(),
                      kTreeSrvSlot);
    }

    [[nodiscard]] core::Result<void> create_road_traffic(const RoadTrafficLayout& layout) {
        if (layout.sites.empty()) {
            return core::Result<void>::ok();
        }
        const RoadTrafficMeshes meshes = build_road_traffic_meshes();
        InstancedModels::Desc models;
        models.vertices = meshes.vertices;
        models.indices = meshes.indices;
        models.meshes = meshes.meshes;
        models.capacities = layout.capacities;
        models.error_base = 128;
        models.name = "road traffic";
        models.keep_statistics = false;
        if (auto r = road_traffic_.create(shared_.device.Get(), models); !r) {
            return r;
        }
        HRESULT hr = create_structured_view(std::span(layout.sites), road_traffic_sites_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(133, "road traffic site view creation failed", hr));
        }
        hr = create_structured_view(std::span(layout.points), road_traffic_points_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(134, "road traffic path view creation failed", hr));
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(RoadTrafficCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &road_traffic_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(
                make_error(135, "road traffic constant buffer creation failed", hr));
        }
        road_traffic_capacity_ = layout.capacities;
        road_traffic_count_ = static_cast<UINT>(layout.sites.size());
        PAT_LOG_INFO(kLogCat, "road traffic: {} sites", road_traffic_count_);
        return core::Result<void>::ok();
    }

    void draw_road_traffic(const MapFrame& frame,
                           const Frustum& frustum,
                           float strength,
                           ID3D11DeviceContext* ctx,
                           ID3D11ShaderResourceView* const* srvs) {
        RoadTrafficCB cb{};
        write_frustum_planes(frustum, cb.frustum);
        std::ranges::copy(road_traffic_.offsets(), cb.offsets.begin());
        cb.capacities = road_traffic_capacity_;
        cb.info[0] = static_cast<float>(road_traffic_count_);
        const float target_h =
            shared_.target_size ? static_cast<float>(std::max(shared_.target_size->h, 1)) : 1.0f;
        cb.info[1] = pixels_per_unit(frame.view_proj, target_h) * std::max(frame.style.detail_range, 0.0f);
        cb.info[2] = strength;
        if (!upload(ctx, road_traffic_cb_.Get(), &cb, sizeof(cb))) {
            return;
        }
        road_traffic_.reset(ctx);
        place(ctx,
              shaders_.road_traffic_cs.Get(),
              road_traffic_cb_.Get(),
              kRoadTrafficCbSlot,
              srvs,
              road_traffic_sites_srv_.Get(),
              road_traffic_,
              (road_traffic_count_ + 63U) / 64U,
              1,
              1,
              kRoadTrafficSiteSrvSlot,
              road_traffic_points_srv_.Get());
        road_traffic_.draw(ctx,
                           shaders_.road_traffic_layout.Get(),
                           shaders_.road_traffic_vs.Get(),
                           shaders_.road_traffic_ps.Get(),
                           kTreeSrvSlot);
    }

    /// Settlement resources (E5-A11): the building models, the static list of building sites (t8) and the
    /// instance regions, one per mesh sized by the sites of its kind.
    [[nodiscard]] core::Result<void> create_settlements(const SettlementLayout& layout) {
        if (layout.sites.empty()) {
            return core::Result<void>::ok();
        }
        const auto ground = build_settlement_ground(
            std::span(layout.sites).first(layout.permanent_sites), map_->width, map_->height);
        if (!ground.texels.empty()) {
            ground_width_ = ground.atlas_width;
            ground_height_ = ground.atlas_height;
            if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R32_UINT,
                                                     ground.pages.data(),
                                                     4,
                                                     ground_pages_srv_,
                                                     "ground pages creation failed",
                                                     ground.columns,
                                                     ground.rows);
                !r) {
                return r;
            }
            if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                     ground.texels.data(),
                                                     4,
                                                     ground_atlas_srv_,
                                                     "ground atlas creation failed",
                                                     ground_width_,
                                                     ground_height_);
                !r) {
                return r;
            }
        }
        for (const BuildingSite& site : layout.sites) {
            const auto kind = static_cast<std::size_t>(site.kind);
            if (kind < kBuildingKindCount && kind != static_cast<std::size_t>(BuildingKind::Outskirts)) {
                max_shadow_height_ = std::max(max_shadow_height_, kBuildingHeights[kind] * site.size);
            }
        }
        const SettlementMeshes meshes = desc_.city_silhouette ? build_city_silhouette(*desc_.city_silhouette)
                                                              : build_settlement_meshes(true);
        for (std::size_t k = 0; k < kBuildingKindCount; ++k) {
            for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
                building_capacity_[k * kBuildingLodCount + lod] = layout.per_kind[k];
            }
            const auto detail = building_detail(static_cast<BuildingKind>(k));
            if (detail.mesh != 0 && detail.mesh < meshes.meshes.size()) {
                building_capacity_[detail.mesh] = layout.per_kind[k];
            }
        }
        building_capacity_[kMarkerMesh] = layout.per_kind[kBuildingKindCount];
        InstancedModels::Desc models;
        models.vertices = meshes.vertices;
        models.indices = meshes.indices;
        models.meshes = meshes.meshes;
        models.capacities = std::span(building_capacity_).first(meshes.meshes.size());
        models.instance_bytes = sizeof(BuildingSite);  // an instance has the same 32 bytes
        models.error_base = 90;
        models.name = "buildings";
        if (auto r = buildings_.create(shared_.device.Get(), models); !r) {
            return r;
        }
        HRESULT hr = create_structured_view(std::span(layout.sites), site_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(95, "building site view creation failed", hr));
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(SettlementCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &settlement_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(96, "settlement constant buffer creation failed", hr));
        }
        site_count_ = layout.sites.size();
        PAT_LOG_INFO(
            kLogCat,
            "settlements: {} settlements, {} hamlets, {} building sites, {} model vertices, {:.1f} MiB",
            layout.settlements,
            layout.hamlets,
            layout.sites.size(),
            meshes.vertices.size(),
            static_cast<double>(layout.sites.size() * sizeof(BuildingSite) + buildings_.byte_size()) /
                (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    /// Settlements (E5-A11): cs_settlements culls the building sites against the frustum and their size on
    /// screen, picks the model (or the marker far away) and appends the instances; one indirect draw per
    /// mesh.
    void draw_settlements(const MapFrame& frame,
                          const Frustum& frustum,
                          float strength,
                          std::size_t visible_sites,
                          ID3D11DeviceContext* ctx,
                          ID3D11ShaderResourceView* const* terrain_srvs) {
        SettlementCB sc{};
        write_frustum_planes(frustum, sc.frustum);
        const float target_h =
            shared_.target_size != nullptr ? static_cast<float>(std::max(shared_.target_size->h, 1)) : 1.0f;
        sc.info[0] = static_cast<float>(visible_sites);
        sc.info[1] = pixels_per_unit(frame.view_proj, target_h) * std::max(frame.style.detail_range, 0.0f);
        sc.info[2] = strength;
        sc.info[3] = std::clamp(frame.style.outskirts, 0.0f, 1.0f);
        sc.lod[0] = kBuildingFadePixels;
        sc.lod[1] = kBuildingLodPixels;
        sc.lod[2] = 8.0f;
        sc.lod[3] = 18.0f;
        sc.house[0] = kHouseFadeStart;
        sc.house[1] = kHouseFadeWidth;
        sc.house[2] = static_cast<float>(mapdata::SettlementRank::Village);
        sc.house[3] = static_cast<float>(mapdata::SettlementRank::Capital);
        for (std::size_t k = 0; k < kBuildingKindCount; ++k) {
            sc.heights[k][0] = kBuildingHeights[k];
            sc.heights[k][3] = settlement_house_model(static_cast<BuildingKind>(k)) ? 1.0f : 0.0f;
            if (!desc_.city_silhouette) {
                const auto detail = building_detail(static_cast<BuildingKind>(k));
                sc.heights[k][1] = static_cast<float>(detail.mesh);
                sc.heights[k][2] = detail.min_pixels;
            }
        }
        for (std::size_t r = 0; r < mapdata::kSettlementRankCount; ++r) {
            sc.marker[r][0] = kMarkerPixels[r];
            sc.marker[r][1] = kMarkerMinTexelPixels[r];
            sc.marker[r][2] = marker_height_limit(static_cast<mapdata::SettlementRank>(r));
        }
        const std::span<const std::uint32_t> offsets = buildings_.offsets();
        for (std::size_t m = 0; m < offsets.size(); ++m) {
            sc.regions[m][0] = static_cast<float>(offsets[m]);
            sc.regions[m][1] = static_cast<float>(building_capacity_[m]);
        }
        if (!upload(ctx, settlement_cb_.Get(), &sc, sizeof(sc))) {
            return;
        }
        buildings_.reset(ctx);
        place(ctx,
              shaders_.building_cs.Get(),
              settlement_cb_.Get(),
              4,
              terrain_srvs,
              site_srv_.Get(),
              buildings_,
              static_cast<UINT>((visible_sites + 63U) / 64U),
              1,
              1);
        // A conservative vertical distance rejects the whole pass on the overview. The vertex shader
        // rejects individual sites before terrain sampling; only nearby buildings shade pixels.
        const float minimum_distance =
            desc_.lock_scenery ? 0.0f : std::max(frame.eye.z - geometry_.relief, 0.0f);
        if (max_shadow_height_ * sc.info[1] > minimum_distance * sc.lod[2]) {
            ID3D11Buffer* shadow_cb = settlement_cb_.Get();
            ctx->VSSetConstantBuffers(4, 1, &shadow_cb);
            ID3D11ShaderResourceView* sites = site_srv_.Get();
            ctx->VSSetShaderResources(kSiteSrvSlot, 1, &sites);
            begin_ground_shadows(ctx, shaders_.building_shadow_vs.Get());
            ctx->DrawInstanced(6, static_cast<UINT>(visible_sites), 0, 0);
            end_ground_shadows(ctx);
            ID3D11ShaderResourceView* none = nullptr;
            ctx->VSSetShaderResources(kSiteSrvSlot, 1, &none);
        }
        buildings_.draw(ctx,
                        shaders_.building_layout.Get(),
                        shaders_.building_vs.Get(),
                        shaders_.building_ps.Get(),
                        kTreeSrvSlot);
    }

    [[nodiscard]] core::Result<void> create_birds() {
        if (bird_flocks_.towns.empty() && bird_flocks_.water.empty()) {
            return core::Result<void>::ok();
        }
        const BirdMeshes mesh = build_bird_meshes();
        InstancedModels::Desc models;
        models.vertices = mesh.vertices;
        models.indices = mesh.indices;
        models.meshes = mesh.ranges;
        models.instance_bytes = sizeof(BirdInstance);
        models.cpu_instance_capacity = kMaxBirdInstances;
        models.error_base = 130;
        models.name = "bird";
        bird_instances_.reserve(kMaxBirdInstances);
        return birds_.create(shared_.device.Get(), models);
    }

    /// Pool of the smoke puffs and mist patches (E5-A12): one quad mesh, the instance region sized for the
    /// most puffs the sites can make, and the mist sites (t9).
    [[nodiscard]] core::Result<void> create_puffs(const SettlementLayout& layout,
                                                  const std::vector<MistSite>& mist) {
        const std::size_t izbas = layout.per_kind[static_cast<std::size_t>(BuildingKind::Izba)] +
                                  layout.per_kind[static_cast<std::size_t>(BuildingKind::RaisedIzba)];
        smoke_capacity_ = std::min<std::size_t>(izbas * kPuffsPerChimney, 24576);
        mist_count_ = mist.size();
        if (smoke_capacity_ + mist_count_ == 0) {
            return core::Result<void>::ok();
        }
        const PuffMesh quad = build_puff_mesh();
        const std::array<ModelMeshRange, 1> ranges = {quad.range};
        const std::array<std::uint32_t, 1> capacity = {
            static_cast<std::uint32_t>(smoke_capacity_ + mist_count_)};
        InstancedModels::Desc models;
        models.vertices = quad.vertices;
        models.indices = quad.indices;
        models.meshes = ranges;
        models.capacities = capacity;
        models.instance_bytes = 32;
        models.error_base = 100;
        models.name = "puffs";
        if (auto r = puffs_.create(shared_.device.Get(), models); !r) {
            return r;
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(PuffCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        HRESULT hr = shared_.device->CreateBuffer(&bd, nullptr, &puff_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(104, "puff constant buffer creation failed", hr));
        }
        if (!mist.empty()) {
            hr = create_structured_view(std::span(mist), mist_srv_);
            if (FAILED(hr)) {
                return core::Result<void>::err(make_error(105, "mist site buffer creation failed", hr));
            }
        }
        PAT_LOG_INFO(kLogCat,
                     "smoke and mist: {} mist sites, room for {} puffs, {:.2f} MiB",
                     mist_count_,
                     smoke_capacity_ + mist_count_,
                     static_cast<double>(puffs_.byte_size() + mist_count_ * sizeof(MistSite)) /
                         (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    /// Smoke and mist (E5-A12): two compute passes append puffs to the pool, one indirect draw blends them
    /// over the finished frame. Capture compacts by site order to keep the alpha blend stable.
    void draw_puffs(const MapFrame& frame,
                    const Frustum& frustum,
                    std::size_t visible_sites,
                    ID3D11DeviceContext* ctx,
                    ID3D11ShaderResourceView* const* terrain_srvs) {
        const bool smoke_on = frame.style.smoke > 0.0f && visible_sites > 0 && site_srv_ && shaders_.smoke_cs;
        const bool mist_on = frame.style.mist > 0.0f && mist_srv_ && shaders_.mist_cs;
        if (!smoke_on && !mist_on) {
            return;
        }
        PuffCB pc{};
        write_frustum_planes(frustum, pc.frustum);
        const float target_h =
            shared_.target_size != nullptr ? static_cast<float>(std::max(shared_.target_size->h, 1)) : 1.0f;
        pc.info[0] = static_cast<float>(visible_sites);
        pc.info[1] = pixels_per_unit(frame.view_proj, target_h) * std::max(frame.style.detail_range, 0.0f);
        pc.info[2] = smoke_on ? std::clamp(frame.style.smoke, 0.0f, 1.0f) : 0.0f;
        pc.info[3] =
            mist_on ? std::clamp(frame.style.mist, 0.0f, 1.0f) *
                          mist_strength(frame.light.sun_elevation_deg, frame.style.winter, frame.style.autumn)
                    : 0.0f;
        pc.misc[0] = smoke_density(frame.style.winter);
        pc.misc[1] = static_cast<float>(mist_count_);
        pc.misc[2] = static_cast<float>(smoke_capacity_ + mist_count_);
        pc.misc[3] = frame.capture_mode ? 1.0f : 0.0f;
        if (!upload(ctx, puff_cb_.Get(), &pc, sizeof(pc))) {
            return;
        }
        puffs_.reset(ctx);
        if (smoke_on) {
            place(ctx,
                  shaders_.smoke_cs.Get(),
                  puff_cb_.Get(),
                  5,
                  terrain_srvs,
                  site_srv_.Get(),
                  puffs_,
                  frame.capture_mode ? 1U : static_cast<UINT>((visible_sites + 63U) / 64U),
                  1,
                  1);
        }
        if (mist_on && pc.info[3] > 0.0f) {
            place(ctx,
                  shaders_.mist_cs.Get(),
                  puff_cb_.Get(),
                  5,
                  terrain_srvs,
                  mist_srv_.Get(),
                  puffs_,
                  frame.capture_mode ? 1U : static_cast<UINT>((mist_count_ + 63U) / 64U),
                  1,
                  1,
                  kMistSrvSlot);
        }
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(blend_alpha_.Get(), blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_test_only_.Get(), 0);
        puffs_.draw(
            ctx, shaders_.puff_layout.Get(), shaders_.puff_vs.Get(), shaders_.puff_ps.Get(), kTreeSrvSlot);
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
    }

    void draw_weather(ID3D11DeviceContext* ctx, bool clouds, UINT instance_count) {
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(blend_alpha_.Get(), blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_test_only_.Get(), 0);
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        if (clouds) {
            ctx->VSSetShader(shaders_.cloud_vs.Get(), nullptr, 0);
            ctx->PSSetShader(shaders_.cloud_ps.Get(), nullptr, 0);
            ctx->Draw(4, 0);
        }
        if (instance_count > 0) {
            ctx->VSSetShader(shaders_.precipitation_vs.Get(), nullptr, 0);
            ctx->PSSetShader(shaders_.precipitation_ps.Get(), nullptr, 0);
            ctx->DrawInstanced(4, instance_count, 0, 0);
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
    }

    /// The sky behind the map (E5-A5): one fullscreen triangle at the far plane, drawn after the terrain with
    /// the same depth test, so only the pixels the landscape left empty are shaded (the covered ones fail
    /// early).
    void draw_sky(const MapFrame& frame, ID3D11DeviceContext* ctx) {
        SkyCB sky{};
        Mat4 inverse = Mat4::identity();
        if (!invert(frame.view_proj, inverse)) {
            return;
        }
        std::memcpy(sky.inv_view_proj, inverse.data(), sizeof(sky.inv_view_proj));
        for (std::size_t i = 0; i < 3; ++i) {
            sky.sky_high[i] = kGoldenHourSky.high[i];
            sky.sky_gold[i] = kGoldenHourSky.gold[i];
        }
        sky.sky_gold[3] = std::clamp(frame.light.sky_gold, 0.0f, 1.0f);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(sky_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return;
        }
        std::memcpy(mapped.pData, &sky, sizeof(sky));
        ctx->Unmap(sky_cb_.Get(), 0);

        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(shaders_.sky_vs.Get(), nullptr, 0);
        ctx->PSSetShader(shaders_.sky_ps.Get(), nullptr, 0);
        ID3D11Buffer* cbs[3] = {frame_cb_.Get(), material_cb_.Get(), sky_cb_.Get()};
        ctx->PSSetConstantBuffers(0, 3, cbs);
        // Other world draws can replace SRVs/samplers. Bind the desk explicitly for the background.
        ID3D11ShaderResourceView* desk = desk_srv_.Get();
        ctx->PSSetShaderResources(kDeskSlot, 1, &desk);
        ID3D11SamplerState* detail = detail_sampler_.Get();
        ctx->PSSetSamplers(1, 1, &detail);
        ctx->Draw(3, 0);
    }

    template <class T>
    [[nodiscard]] core::Result<void> make_texture(DXGI_FORMAT format,
                                                  const void* data,
                                                  std::uint32_t bytes_per_texel,
                                                  ComPtr<ID3D11ShaderResourceView>& srv,
                                                  const char* what,
                                                  std::uint32_t width = 0,  // 0: the map size
                                                  std::uint32_t height = 0,
                                                  bool mipmapped = false,
                                                  ComPtr<ID3D11Texture2D>* writable = nullptr) {
        width = width == 0 ? map_->width : width;
        height = height == 0 ? map_->height : height;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = mipmapped ? 0U : 1U;
        td.ArraySize = 1;
        td.Format = format;
        td.SampleDesc.Count = 1;
        td.Usage = (mipmapped || writable != nullptr) ? D3D11_USAGE_DEFAULT : D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (mipmapped) {
            td.BindFlags |= D3D11_BIND_RENDER_TARGET;
            td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        }
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = data;
        init.SysMemPitch = width * bytes_per_texel;
        ComPtr<ID3D11Texture2D> tex;
        HRESULT hr = shared_.device->CreateTexture2D(&td, mipmapped ? nullptr : &init, &tex);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(40, what, hr));
        }
        hr = shared_.device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(41, what, hr));
        }
        if (mipmapped) {
            shared_.context->UpdateSubresource(tex.Get(), 0, nullptr, data, init.SysMemPitch, 0);
            shared_.context->GenerateMips(srv.Get());
        }
        if (writable != nullptr) {
            *writable = std::move(tex);
        }
        return core::Result<void>::ok();
    }

    void upload_palette(const std::vector<std::uint32_t>& pal) {
        D3D11_BOX box{0, 0, 0, kPaletteWidth, palette_rows_, 1};
        shared_.context->UpdateSubresource(palette_tex_.Get(), 0, &box, pal.data(), kPaletteWidth * 4U, 0);
    }

    [[nodiscard]] core::Result<void> create_textures() {
        if (!desc_.desk_texture.empty()) {
            std::vector<std::uint8_t> pixels;
            PixelSize size{};
            if (!decode_image_file(desc_.desk_texture, pixels, size)) {
                PAT_LOG_WARN(kLogCat, "cannot load cartography desk '{}'", desc_.desk_texture.string());
            } else if (auto r = make_texture<std::uint8_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                           pixels.data(),
                                                           4,
                                                           desk_srv_,
                                                           "desk texture creation failed",
                                                           static_cast<std::uint32_t>(size.w),
                                                           static_cast<std::uint32_t>(size.h),
                                                           true);
                       !r) {
                return r;
            }
        }
        static const auto material = build_ground_material();
        if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                 material.data(),
                                                 4,
                                                 ground_material_srv_,
                                                 "ground material creation failed",
                                                 kGroundMaterialSize,
                                                 kGroundMaterialSize,
                                                 true);
            !r) {
            return r;
        }
        // Lakes are drawn at their mirror (#801); without a water mask these are the map's heights.
        const std::vector<std::uint16_t> lifted = display_heights(*map_);
        if (auto r = make_texture<std::uint16_t>(DXGI_FORMAT_R16_UNORM,
                                                 lifted.empty() ? map_->heights.data() : lifted.data(),
                                                 2,
                                                 height_srv_,
                                                 "height texture creation failed");
            !r) {
            return r;
        }
        // Water mask (#801): only maps that have one; the shader otherwise uses "height <= sea_level".
        if (const std::vector<std::uint8_t> codes = water_codes(*map_); !codes.empty()) {
            if (auto r = make_texture<std::uint8_t>(
                    DXGI_FORMAT_R8_UNORM, codes.data(), 1, water_srv_, "water texture creation failed");
                !r) {
                return r;
            }
        }
        if (auto r = make_texture<std::uint16_t>(DXGI_FORMAT_R16_UINT,
                                                 map_->provinces.data(),
                                                 2,
                                                 province_srv_,
                                                 "province texture creation failed");
            !r) {
            return r;
        }
        if (auto r = make_texture<std::uint8_t>(DXGI_FORMAT_R8_UINT,
                                                map_->materials.data(),
                                                1,
                                                material_srv_,
                                                "material texture creation failed");
            !r) {
            return r;
        }

        // Normals are derived data (not stored in the map file): world-space slopes of the displayed surface.
        const double metres_per_pixel = (static_cast<double>(map_->metres_per_unit_milli) / 1000.0) *
                                        65535.0 / std::max(static_cast<double>(geometry_.relief), 1e-6);
        const std::vector<std::int8_t> normals = mapdata::compute_normals(*map_, metres_per_pixel);
        if (auto r = make_texture<std::int8_t>(
                DXGI_FORMAT_R8G8_SNORM, normals.data(), 2, normal_srv_, "normal texture creation failed");
            !r) {
            return r;
        }

        // Palette: one texel per province id; one prebuilt palette per mode, swapped with UpdateSubresource.
        palette_rows_ =
            static_cast<std::uint32_t>((map_->province_list.size() + kPaletteWidth) / kPaletteWidth);
        for (std::size_t m = 0; m < static_cast<std::size_t>(MapMode::Count); ++m) {
            palettes_[m] = build_palette(*map_, static_cast<MapMode>(m), palette_rows_);
        }
        // The texture has twice the rows: the backdrop of background polities follows the palette
        // (set_backdrop).
        D3D11_TEXTURE2D_DESC pd{};
        pd.Width = kPaletteWidth;
        pd.Height = 2U * palette_rows_;
        pd.MipLevels = 1;
        pd.ArraySize = 1;
        pd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        pd.SampleDesc.Count = 1;
        pd.Usage = D3D11_USAGE_DEFAULT;
        pd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = shared_.device->CreateTexture2D(&pd, nullptr, &palette_tex_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(42, "palette texture creation failed", hr));
        }
        hr = shared_.device->CreateShaderResourceView(palette_tex_.Get(), nullptr, &palette_srv_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(43, "palette view creation failed", hr));
        }
        set_mode(MapMode::Owners);
        return core::Result<void>::ok();
    }

    [[nodiscard]] core::Result<void> create_mesh() {
        const int cells = geometry_.patch_cells;
        const int verts = cells + 1;

        std::vector<float> grid;
        grid.reserve(static_cast<std::size_t>(verts) * static_cast<std::size_t>(verts) * 2);
        for (int j = 0; j < verts; ++j) {
            for (int i = 0; i < verts; ++i) {
                grid.push_back(static_cast<float>(i));
                grid.push_back(static_cast<float>(j));
            }
        }
        std::vector<std::uint16_t> indices;
        indices.reserve(static_cast<std::size_t>(cells) * static_cast<std::size_t>(cells) * 6);
        for (int j = 0; j < cells; ++j) {
            for (int i = 0; i < cells; ++i) {
                const auto a = static_cast<std::uint16_t>(j * verts + i);
                const auto b = static_cast<std::uint16_t>(a + 1);
                const auto c = static_cast<std::uint16_t>(a + verts);
                const auto d = static_cast<std::uint16_t>(c + 1);
                indices.insert(indices.end(), {a, b, c, b, d, c});
            }
        }
        index_count_ = static_cast<UINT>(indices.size());

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(grid.size() * sizeof(float));
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = grid.data();
        HRESULT hr = shared_.device->CreateBuffer(&bd, &init, &grid_vb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(44, "patch vertex buffer creation failed", hr));
        }
        bd.ByteWidth = static_cast<UINT>(indices.size() * sizeof(std::uint16_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        init.pSysMem = indices.data();
        hr = shared_.device->CreateBuffer(&bd, &init, &index_buffer_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(45, "patch index buffer creation failed", hr));
        }

        bd = {};
        bd.ByteWidth = static_cast<UINT>(kMaxNodes * sizeof(float) * 4);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &instance_vb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(46, "instance buffer creation failed", hr));
        }
        return core::Result<void>::ok();
    }

    [[nodiscard]] core::Result<void> create_state() {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(FrameCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        HRESULT hr = shared_.device->CreateBuffer(&bd, nullptr, &frame_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(47, "frame constant buffer creation failed", hr));
        }

        bd.ByteWidth = sizeof(SkyCB);
        hr = shared_.device->CreateBuffer(&bd, nullptr, &sky_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(55, "sky constant buffer creation failed", hr));
        }

        MaterialCB mc{};
        for (std::size_t i = 0; i < kMaterialColors.size(); ++i) {
            mc.colors[i][0] = kMaterialColors[i][0];
            mc.colors[i][1] = kMaterialColors[i][1];
            mc.colors[i][2] = kMaterialColors[i][2];
            mc.colors[i][3] = 1.0f;
        }
        bd = {};
        bd.ByteWidth = sizeof(MaterialCB);
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = &mc;
        hr = shared_.device->CreateBuffer(&bd, &init, &material_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(48, "material constant buffer creation failed", hr));
        }

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = shared_.device->CreateSamplerState(&sd, &sampler_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(49, "sampler creation failed", hr));
        }
        // Oblique views compress both grass and crowns along the view ray.
        sd.Filter = D3D11_FILTER_ANISOTROPIC;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxAnisotropy = 8;
        hr = shared_.device->CreateSamplerState(&sd, &detail_sampler_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(49, "detail sampler creation failed", hr));
        }

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = TRUE;
        hr = shared_.device->CreateRasterizerState(&rd, &raster_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(50, "rasterizer state creation failed", hr));
        }

        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = TRUE;
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        hr = shared_.device->CreateDepthStencilState(&dd, &depth_on_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(51, "depth state creation failed", hr));
        }
        dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        hr = shared_.device->CreateDepthStencilState(&dd, &depth_test_only_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(51, "depth state creation failed", hr));
        }

        D3D11_BLEND_DESC blend{};
        blend.RenderTarget[0].BlendEnable = TRUE;
        blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
        blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = shared_.device->CreateBlendState(&blend, &blend_alpha_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(61, "river blend state creation failed", hr));
        }
        return core::Result<void>::ok();
    }

    /// Compiles everything first and swaps the shaders in only if all of it succeeded.
    [[nodiscard]] core::Result<void> build_shaders() {
        auto source = source_.load();
        if (!source) {
            return core::Result<void>::err(source.error());
        }
        auto vs_blob = compile_hlsl(source.value(), kTerrainShaderFile, "vs_main", "vs_5_0");
        if (!vs_blob) {
            return core::Result<void>::err(vs_blob.error());
        }
        auto ps_blob = compile_hlsl(source.value(), kTerrainShaderFile, "ps_main", "ps_5_0");
        if (!ps_blob) {
            return core::Result<void>::err(ps_blob.error());
        }
        ShaderSet next;
        HRESULT hr = shared_.device->CreateVertexShader(
            vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), nullptr, &next.vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(52, "terrain vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(
            ps_blob.value()->GetBufferPointer(), ps_blob.value()->GetBufferSize(), nullptr, &next.ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(53, "terrain pixel shader creation failed", hr));
        }
        auto sky = build_shader_pair(source.value(), "vs_sky", "ps_sky", 56, next.sky_vs, next.sky_ps);
        if (!sky) {
            return sky;
        }
        auto river_vs_blob = compile_hlsl(source.value(), kTerrainShaderFile, "vs_river", "vs_5_0");
        if (!river_vs_blob) {
            return core::Result<void>::err(river_vs_blob.error());
        }
        auto river_ps_blob = compile_hlsl(source.value(), kTerrainShaderFile, "ps_river", "ps_5_0");
        if (!river_ps_blob) {
            return core::Result<void>::err(river_ps_blob.error());
        }
        hr = shared_.device->CreateVertexShader(river_vs_blob.value()->GetBufferPointer(),
                                                river_vs_blob.value()->GetBufferSize(),
                                                nullptr,
                                                &next.river_vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(62, "river vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(river_ps_blob.value()->GetBufferPointer(),
                                               river_ps_blob.value()->GetBufferSize(),
                                               nullptr,
                                               &next.river_ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(63, "river pixel shader creation failed", hr));
        }
        const D3D11_INPUT_ELEMENT_DESC river_elements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TANGENT", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        hr = shared_.device->CreateInputLayout(river_elements,
                                               3,
                                               river_vs_blob.value()->GetBufferPointer(),
                                               river_vs_blob.value()->GetBufferSize(),
                                               &next.river_layout);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(64, "river input layout creation failed", hr));
        }
        auto road_vs_blob = compile_hlsl(source.value(), kTerrainShaderFile, "vs_road", "vs_5_0");
        if (!road_vs_blob) {
            return core::Result<void>::err(road_vs_blob.error());
        }
        auto road_ps_blob = compile_hlsl(source.value(), kTerrainShaderFile, "ps_road", "ps_5_0");
        if (!road_ps_blob) {
            return core::Result<void>::err(road_ps_blob.error());
        }
        hr = shared_.device->CreateVertexShader(road_vs_blob.value()->GetBufferPointer(),
                                                road_vs_blob.value()->GetBufferSize(),
                                                nullptr,
                                                &next.road_vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(62, "road vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(road_ps_blob.value()->GetBufferPointer(),
                                               road_ps_blob.value()->GetBufferSize(),
                                               nullptr,
                                               &next.road_ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(63, "road pixel shader creation failed", hr));
        }
        if (road_crossing_.count > 0) {
            auto ps = compile_hlsl(source.value(), kTerrainShaderFile, "ps_road_crossing", "ps_5_0");
            if (!ps) {
                return core::Result<void>::err(ps.error());
            }
            hr = shared_.device->CreatePixelShader(
                ps.value()->GetBufferPointer(), ps.value()->GetBufferSize(), nullptr, &next.road_crossing_ps);
            if (FAILED(hr)) {
                return core::Result<void>::err(
                    make_error(65, "road crossing pixel shader creation failed", hr));
            }
        }
        if (vegetation_srv_) {  // only maps with a vegetation layer have a forest to draw
            if (auto r = build_model_shaders(source.value(),
                                             "cs_trees",
                                             "vs_tree",
                                             "ps_tree",
                                             71,
                                             next.tree_cs,
                                             next.tree_vs,
                                             next.tree_ps,
                                             next.tree_layout);
                !r) {
                return r;
            }
            if (auto r =
                    build_model_compute_shader(source.value(), "cs_tree_prefix", 71, next.tree_prefix_cs);
                !r) {
                return r;
            }
            if (auto r =
                    build_model_compute_shader(source.value(), "cs_tree_scatter", 71, next.tree_scatter_cs);
                !r) {
                return r;
            }
        }
        if (site_srv_) {  // only maps with settlements
            if (auto r = build_model_shaders(source.value(),
                                             "cs_settlements",
                                             "vs_building",
                                             "ps_building",
                                             97,
                                             next.building_cs,
                                             next.building_vs,
                                             next.building_ps,
                                             next.building_layout);
                !r) {
                return r;
            }
        }
        const auto shadow_vertex = [&](const char* entry,
                                       ComPtr<ID3D11VertexShader>& shader) -> core::Result<void> {
            auto shadow_vs = compile_hlsl(source.value(), kTerrainShaderFile, entry, "vs_5_0");
            if (!shadow_vs) {
                return core::Result<void>::err(shadow_vs.error());
            }
            const HRESULT result = shared_.device->CreateVertexShader(
                shadow_vs.value()->GetBufferPointer(), shadow_vs.value()->GetBufferSize(), nullptr, &shader);
            if (FAILED(result)) {
                return core::Result<void>::err(
                    make_error(99, "ground shadow vertex shader creation failed", result));
            }
            return core::Result<void>::ok();
        };
        if (site_srv_) {
            if (auto r = shadow_vertex("vs_building_shadow", next.building_shadow_vs); !r) {
                return r;
            }
        }
        if (vegetation_srv_) {
            if (auto r = shadow_vertex("vs_tree_shadow", next.tree_shadow_vs); !r) {
                return r;
            }
        }
        if (vegetation_srv_ || site_srv_) {
            auto shadow_ps = compile_hlsl(source.value(), kTerrainShaderFile, "ps_ground_shadow", "ps_5_0");
            if (!shadow_ps) {
                return core::Result<void>::err(shadow_ps.error());
            }
            hr = shared_.device->CreatePixelShader(shadow_ps.value()->GetBufferPointer(),
                                                   shadow_ps.value()->GetBufferSize(),
                                                   nullptr,
                                                   &next.ground_shadow_ps);
            if (FAILED(hr)) {
                return core::Result<void>::err(
                    make_error(99, "ground shadow pixel shader creation failed", hr));
            }
        }
        if (puffs_.ready()) {  // smoke and mist (E5-A12)
            if (auto r = build_model_shaders(source.value(),
                                             "cs_smoke",
                                             "vs_puff",
                                             "ps_puff",
                                             106,
                                             next.smoke_cs,
                                             next.puff_vs,
                                             next.puff_ps,
                                             next.puff_layout);
                !r) {
                return r;
            }
            ComPtr<ID3D11VertexShader> unused_vs;
            ComPtr<ID3D11PixelShader> unused_ps;
            ComPtr<ID3D11InputLayout> unused_layout;
            if (auto r = build_model_shaders(source.value(),
                                             "cs_mist",
                                             "vs_puff",
                                             "ps_puff",
                                             110,
                                             next.mist_cs,
                                             unused_vs,
                                             unused_ps,
                                             unused_layout);
                !r) {
                return r;
            }
        }
        if (birds_.ready()) {
            const auto model_elements = InstancedModels::input_layout();
            std::vector<D3D11_INPUT_ELEMENT_DESC> bird_elements(model_elements.begin(), model_elements.end());
            bird_elements.push_back(
                {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1});
            bird_elements.push_back(
                {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1});
            if (auto r = build_model_draw_shaders(source.value(),
                                                  "vs_bird",
                                                  "ps_bird",
                                                  133,
                                                  bird_elements,
                                                  next.bird_vs,
                                                  next.bird_ps,
                                                  next.bird_layout);
                !r) {
                return r;
            }
        }
        if (vessels_.ready()) {
            if (auto r = build_model_shaders(source.value(),
                                             "cs_vessels",
                                             "vs_vessel",
                                             "ps_building",
                                             122,
                                             next.vessel_cs,
                                             next.vessel_vs,
                                             next.vessel_ps,
                                             next.vessel_layout);
                !r) {
                return r;
            }
        }
        if (road_traffic_.ready()) {
            if (auto r = build_model_shaders(source.value(),
                                             "cs_road_traffic",
                                             "vs_building",
                                             "ps_building",
                                             136,
                                             next.road_traffic_cs,
                                             next.road_traffic_vs,
                                             next.road_traffic_ps,
                                             next.road_traffic_layout);
                !r) {
                return r;
            }
        }
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        };
        hr = shared_.device->CreateInputLayout(
            elements, 2, vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), &next.layout);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(54, "terrain input layout creation failed", hr));
        }
        auto weather = build_shader_pair(
            source.value(), "vs_cloud_layer", "ps_cloud_layer", 107, next.cloud_vs, next.cloud_ps);
        if (!weather) {
            return weather;
        }
        weather = build_shader_pair(source.value(),
                                    "vs_precipitation",
                                    "ps_precipitation",
                                    85,
                                    next.precipitation_vs,
                                    next.precipitation_ps);
        if (!weather) {
            return weather;
        }
        shaders_ = std::move(next);
        forest_placement_.reset();
        return core::Result<void>::ok();
    }

    // Only the mesh path needs the vertex blob to create an input layout.
    [[nodiscard]] core::Result<void> build_shader_pair(const std::string& source,
                                                       const char* vs_entry,
                                                       const char* ps_entry,
                                                       int error_base,
                                                       ComPtr<ID3D11VertexShader>& vs,
                                                       ComPtr<ID3D11PixelShader>& ps,
                                                       ComPtr<ID3DBlob>* vertex_code = nullptr) {
        auto vs_blob = compile_hlsl(source, kTerrainShaderFile, vs_entry, "vs_5_0");
        if (!vs_blob) {
            return core::Result<void>::err(vs_blob.error());
        }
        auto ps_blob = compile_hlsl(source, kTerrainShaderFile, ps_entry, "ps_5_0");
        if (!ps_blob) {
            return core::Result<void>::err(ps_blob.error());
        }
        HRESULT hr = shared_.device->CreateVertexShader(
            vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), nullptr, &vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(error_base, "vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(
            ps_blob.value()->GetBufferPointer(), ps_blob.value()->GetBufferSize(), nullptr, &ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(error_base + 1, "pixel shader creation failed", hr));
        }
        if (vertex_code != nullptr) {
            *vertex_code = std::move(vs_blob.value());
        }
        return core::Result<void>::ok();
    }

    /// Placement compute shader and the vertex and pixel shaders of instanced models (E5-A8 trees, E5-A11
    /// buildings); error codes error_base + 0..3.
    [[nodiscard]] core::Result<void> build_model_shaders(const std::string& source,
                                                         const char* cs_entry,
                                                         const char* vs_entry,
                                                         const char* ps_entry,
                                                         int error_base,
                                                         ComPtr<ID3D11ComputeShader>& cs,
                                                         ComPtr<ID3D11VertexShader>& vs,
                                                         ComPtr<ID3D11PixelShader>& ps,
                                                         ComPtr<ID3D11InputLayout>& layout) {
        if (auto r = build_model_compute_shader(source, cs_entry, error_base, cs); !r) {
            return r;
        }
        return build_model_draw_shaders(
            source, vs_entry, ps_entry, error_base + 1, InstancedModels::input_layout(), vs, ps, layout);
    }

    [[nodiscard]] core::Result<void> build_model_compute_shader(const std::string& source,
                                                                const char* entry,
                                                                int error_code,
                                                                ComPtr<ID3D11ComputeShader>& shader) {
        auto cs_blob = compile_hlsl(source, kTerrainShaderFile, entry, "cs_5_0");
        if (!cs_blob) {
            return core::Result<void>::err(cs_blob.error());
        }
        const HRESULT hr = shared_.device->CreateComputeShader(
            cs_blob.value()->GetBufferPointer(), cs_blob.value()->GetBufferSize(), nullptr, &shader);
        if (FAILED(hr)) {
            return core::Result<void>::err(
                make_error(error_code, "model placement shader creation failed", hr));
        }
        return core::Result<void>::ok();
    }

    [[nodiscard]] core::Result<void>
    build_model_draw_shaders(const std::string& source,
                             const char* vs_entry,
                             const char* ps_entry,
                             int error_base,
                             std::span<const D3D11_INPUT_ELEMENT_DESC> elements,
                             ComPtr<ID3D11VertexShader>& vs,
                             ComPtr<ID3D11PixelShader>& ps,
                             ComPtr<ID3D11InputLayout>& layout) {
        ComPtr<ID3DBlob> code;
        auto pair = build_shader_pair(source, vs_entry, ps_entry, error_base, vs, ps, &code);
        if (!pair) {
            return pair;
        }
        const HRESULT hr = shared_.device->CreateInputLayout(elements.data(),
                                                             static_cast<UINT>(elements.size()),
                                                             code->GetBufferPointer(),
                                                             code->GetBufferSize(),
                                                             &layout);
        if (FAILED(hr)) {
            return core::Result<void>::err(
                make_error(error_base + 2, "model input layout creation failed", hr));
        }
        return core::Result<void>::ok();
    }

    D3D11Shared shared_;
    const mapdata::MapData* map_;
    MapViewDesc desc_;
    TerrainGeometry geometry_;
    ShaderSource source_;

    ComPtr<ID3D11ShaderResourceView> height_srv_;
    ComPtr<ID3D11ShaderResourceView> normal_srv_;
    ComPtr<ID3D11ShaderResourceView> province_srv_;
    ComPtr<ID3D11ShaderResourceView> material_srv_;
    ComPtr<ID3D11ShaderResourceView> water_srv_;  ///< Null when the map has no water mask.
    ComPtr<ID3D11Texture2D> palette_tex_;
    ComPtr<ID3D11ShaderResourceView> palette_srv_;
    ComPtr<ID3D11Buffer> grid_vb_;
    ComPtr<ID3D11Buffer> index_buffer_;
    ComPtr<ID3D11Buffer> instance_vb_;
    ComPtr<ID3D11Buffer> frame_cb_;
    ComPtr<ID3D11Buffer> material_cb_;
    ComPtr<ID3D11Buffer> sky_cb_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> depth_on_;
    ComPtr<ID3D11DepthStencilState> depth_test_only_;  ///< Rivers: tested against the terrain, not written.
    ComPtr<ID3D11BlendState> blend_alpha_;
    RibbonBuffers river_;
    InstancedModels vessels_;
    ComPtr<ID3D11ShaderResourceView> vessel_sites_srv_;
    ComPtr<ID3D11ShaderResourceView> vessel_points_srv_;
    ComPtr<ID3D11Buffer> vessel_cb_;
    UINT vessel_count_ = 0;
    RibbonBuffers road_;
    RibbonBuffers road_crossing_;
    InstancedModels road_traffic_;
    ComPtr<ID3D11ShaderResourceView> road_traffic_sites_srv_;
    ComPtr<ID3D11ShaderResourceView> road_traffic_points_srv_;
    ComPtr<ID3D11Buffer> road_traffic_cb_;
    std::array<std::uint32_t, kRoadTrafficKindCount> road_traffic_capacity_{};
    UINT road_traffic_count_ = 0;
    // Forest (E5-A8); all null without a vegetation layer.
    ComPtr<ID3D11ShaderResourceView> vegetation_srv_;
    ComPtr<ID3D11ShaderResourceView> canopy_srv_;
    ComPtr<ID3D11ShaderResourceView> woodland_srv_;
    ComPtr<ID3D11SamplerState> detail_sampler_;
    ComPtr<ID3D11ShaderResourceView> ground_material_srv_;
    ComPtr<ID3D11ShaderResourceView> ground_pages_srv_;
    ComPtr<ID3D11ShaderResourceView> ground_atlas_srv_;
    ComPtr<ID3D11ShaderResourceView> desk_srv_;
    std::uint32_t ground_width_ = 0;
    std::uint32_t ground_height_ = 0;
    InstancedModels trees_;
    std::optional<ForestPlacementKey> forest_placement_;
    ComPtr<ID3D11Buffer> forest_cb_;
    ComPtr<ID3D11Buffer> tree_work_;
    ComPtr<ID3D11UnorderedAccessView> tree_work_uav_;
    ComPtr<ID3D11Texture2D> vegetation_updates_;
    std::vector<DatedForestRow> dated_rows_;
    std::size_t active_rows_ = 0;
    ComPtr<ID3D11Buffer> tree_shadow_args_;
    float forest_uv_scale_[2] = {0.0f, 0.0f};
    std::vector<ForestTile> forest_tiles_;
    std::size_t last_forest_tiles_ = 0;
    // Settlements (E5-A11); all null without settlements.
    InstancedModels buildings_;
    std::array<std::uint32_t, kSettlementDrawCount> building_capacity_{};
    ComPtr<ID3D11ShaderResourceView> site_srv_;
    ComPtr<ID3D11Buffer> settlement_cb_;
    std::size_t site_count_ = 0;
    std::size_t permanent_site_count_ = 0;
    std::vector<SettlementLayout::DatedRange> dated_site_ranges_;
    float max_shadow_height_ = 0.0f;
    bool last_settlement_draw_ = false;
    // Smoke and mist (E5-A12): one pool of puffs, the mist sites; null without sites.
    InstancedModels puffs_;
    ComPtr<ID3D11ShaderResourceView> mist_srv_;
    ComPtr<ID3D11Buffer> puff_cb_;
    std::size_t smoke_capacity_ = 0;
    std::size_t mist_count_ = 0;
    BirdFlockLayout bird_flocks_;
    std::vector<BirdInstance> bird_instances_;
    InstancedModels birds_;
    ShaderSet shaders_;

    std::array<std::vector<std::uint32_t>, static_cast<std::size_t>(MapMode::Count)> palettes_;
    std::uint32_t palette_rows_ = 1;
    bool backdrop_on_ = false;  ///< set_backdrop gave at least one background province (E5-A15)
    MapMode mode_ = MapMode::Terrain;
    bool palette_valid_ = false;
    UINT index_count_ = 0;
    std::vector<TerrainNode> nodes_;
    std::size_t last_nodes_ = 0;
};

}  // namespace

core::Result<std::unique_ptr<IMapView>>
create_d3d11_map_view(const D3D11Shared& shared, const mapdata::MapData& map, const MapViewDesc& desc) {
    if (map.pixel_count() == 0 || map.heights.size() != map.pixel_count() ||
        map.provinces.size() != map.pixel_count() || map.materials.size() != map.pixel_count() ||
        map.province_list.size() > 65535) {
        return core::Result<std::unique_ptr<IMapView>>::err(core::Error{60, "map layers are inconsistent"});
    }
    auto view = std::make_unique<D3D11MapView>(shared, map, desc);
    if (auto r = view->init(); !r) {
        return core::Result<std::unique_ptr<IMapView>>::err(r.error());
    }
    return core::Result<std::unique_ptr<IMapView>>::ok(std::move(view));
}

}  // namespace pat::engine
