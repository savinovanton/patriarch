#include "d3d11_map_view.hpp"

#include "pat/core/log.hpp"
#include "pat/engine/camera.hpp"
#include "pat/engine/forest.hpp"
#include "pat/engine/river_mesh.hpp"
#include "pat/engine/sky.hpp"
#include "pat/mapdata/map_validate.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

// Defined in the generated embedded_shaders.cpp (the contents of shaders/terrain.hlsl).
namespace pat::engine::embedded {
extern const char* const kTerrainHlsl;
}

namespace pat::engine {

namespace {

using namespace d3d11;

constexpr const char* kTerrainShaderFile = "terrain.hlsl";
constexpr std::size_t kMaxNodes = 4096;
constexpr std::size_t kMaxLevels = 16;
constexpr std::uint32_t kPaletteWidth = 256;
constexpr UINT kTerrainSrvCount = 7;  // t0..t6 of terrain.hlsl
constexpr UINT kTreeSrvSlot = 7;      // t7: the tree instances (E5-A8)
constexpr UINT kArgsPerDraw = 5;      // D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS
constexpr UINT kTreeArgsBytes = static_cast<UINT>(kTreeMeshCount) * kArgsPerDraw * 4U;
constexpr std::size_t kTreeStatsLag = 3;  // staging copies of the draw arguments in flight

// Must match FrameConstants in terrain.hlsl (all members are float4-aligned).
struct FrameCB {
    float view_proj[16];
    float eye_zoom[4];
    float map_info[4];
    float select_info[4];
    float lod_ranges[kMaxLevels];
    float patch_info[4];
    float sun_dir[4];      // xyz = unit vector towards the sun (x east, y south, z up)
    float light_info[4];   // x = shadow strength, y = shadow steps, z = haze, w = longest shadow in texels
    float sun_color[4];    // rgb = sunlight colour times intensity
    float ambient_mul[4];  // rgb = multiplier of the day ambient light
    float haze_color[4];   // rgb = colour of the haze
    float style_info[4];   // x = winter palette, y = grading strength, z = vignette, w = painted borders
    float view_info[4];    // x, y = target size in pixels, z, w = their reciprocals
    float season_info[4];  // x = autumn tint
    float paint_info[4];   // x = painterly strength, y, z = wind direction (unit, x east, y south), w = focus
                           // distance
    float farm_info[4];    // x = farmland strips strength
    float water_info[4];   // x = 1 when the water comes from the water texture (map with a water mask, #801),
                           // y = rivers and ice strength (E5-A10)
    float forest_info[4];  // x = forest strength (E5-A8), y = trees start to shrink, z = trees gone, w =
                           // vegetation bound
    float forest_uv[4];    // xy = texel to vegetation uv, z = distance of the simple tree models
    float backdrop_info[4];  // x = 1 when background polities are set (E5-A15), y = first palette row of them
};
static_assert(sizeof(FrameCB) % 16 == 0, "constant buffers are 16-byte aligned");

struct MaterialCB {
    float colors[16][4];
};

// Must match ForestConstants in terrain.hlsl (E5-A8).
struct ForestCB {
    float frustum[6][4];
    float
        grid[4];  // x = tile edge, y = candidate places per tile edge, z = tree height, w = capacity per mesh
    float lod[4];  // x = tile count
    float tiles[kMaxForestTiles][4];
};
static_assert(sizeof(ForestCB) % 16 == 0, "constant buffers are 16-byte aligned");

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

/// Distance from the eye to the ground (sea level) under the centre of the screen: the point the camera looks
/// at stays sharp, the painterly depth of field (E5-A6) softens what lies far behind it. Very large when the
/// centre of the screen is above the horizon (nothing is softened then).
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
            desc_.rivers = {};  // not kept: the caller's storage may go away after the view is created
            if (auto r = create_rivers(rivers); !r) {
                return r;
            }
            if (auto r = create_forest(rivers); !r) {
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
        if (nodes_.empty()) {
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
        {
            constexpr float kDegToRad = 3.14159265f / 180.0f;
            const float wind = frame.style.wind_azimuth_deg * kDegToRad;
            cb.paint_info[0] = std::clamp(frame.style.painterly, 0.0f, 1.0f);
            cb.paint_info[1] = std::sin(wind);
            cb.paint_info[2] = -std::cos(wind);
            cb.paint_info[3] = focus_distance(frame);
        }
        cb.farm_info[0] = std::clamp(frame.style.farmland, 0.0f, 1.0f);
        cb.water_info[0] = water_srv_ ? 1.0f : 0.0f;
        cb.backdrop_info[0] = backdrop_on_ ? 1.0f : 0.0f;
        cb.backdrop_info[1] = static_cast<float>(palette_rows_);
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
            const ForestRange range =
                forest_range(pixels_per_unit(frame.view_proj, cb.view_info[1]), frame.style.forest_range);
            cb.farm_info[1] = 1.0f;  // farmland strips take the farmland density (A9)
            cb.forest_info[0] = strength;
            cb.forest_info[1] = range.fade;
            cb.forest_info[2] = range.end;
            cb.forest_info[3] = 1.0f;
            cb.forest_uv[0] = forest_uv_scale_[0];
            cb.forest_uv[1] = forest_uv_scale_[1];
            cb.forest_uv[2] = range.lod;
            if (strength > 0.0f) {
                select_forest_tiles(geometry_, frame.eye, frustum, range.end, forest_tiles_);
            }
        }
        last_forest_tiles_ = forest_tiles_.size();

        if (SUCCEEDED(ctx->Map(frame_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &cb, sizeof(cb));
            ctx->Unmap(frame_cb_.Get(), 0);
        }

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
        ID3D11ShaderResourceView* srvs[kTerrainSrvCount] = {height_srv_.Get(),
                                                            normal_srv_.Get(),
                                                            province_srv_.Get(),
                                                            material_srv_.Get(),
                                                            palette_srv_.Get(),
                                                            water_srv_.Get(),
                                                            vegetation_srv_.Get()};
        ctx->VSSetShaderResources(0, kTerrainSrvCount, srvs);
        ctx->PSSetShaderResources(0, kTerrainSrvCount, srvs);
        ID3D11SamplerState* samplers[1] = {sampler_.Get()};
        ctx->VSSetSamplers(0, 1, samplers);
        ctx->PSSetSamplers(0, 1, samplers);
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
        ctx->RSSetState(raster_.Get());

        ctx->DrawIndexedInstanced(index_count_, static_cast<UINT>(nodes_.size()), 0, 0, 0);

        if (!forest_tiles_.empty() && shaders_.tree_cs) {
            draw_forest(frustum, ctx, srvs);
        }

        if (river_index_count_ > 0 && cb.water_info[1] > 0.0f) {
            draw_rivers(ctx);
        }

        if (frame.light.sky) {
            draw_sky(frame, ctx);
        }

        // Leave no terrain resources bound (the quad pass and later passes expect a clean slate).
        ID3D11ShaderResourceView* none[kTerrainSrvCount] = {};
        ctx->VSSetShaderResources(0, kTerrainSrvCount, none);
        ctx->PSSetShaderResources(0, kTerrainSrvCount, none);
        if (shared_.invalidate_pipeline != nullptr) {
            *shared_.invalidate_pipeline = true;
        }
    }

    [[nodiscard]] const TerrainGeometry& geometry() const override { return geometry_; }
    [[nodiscard]] std::size_t last_node_count() const override { return last_nodes_; }
    [[nodiscard]] std::size_t last_forest_tile_count() const override { return last_forest_tiles_; }
    [[nodiscard]] std::size_t last_tree_count() const override {
        if (last_forest_tiles_ > 0) {
            poll_tree_stats();
        }
        return last_trees_ * (last_forest_tiles_ > 0 ? 1U : 0U);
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
        ComPtr<ID3D11VertexShader> river_vs;
        ComPtr<ID3D11PixelShader> river_ps;
        ComPtr<ID3D11InputLayout> river_layout;
        ComPtr<ID3D11ComputeShader> tree_cs;
        ComPtr<ID3D11VertexShader> tree_vs;
        ComPtr<ID3D11PixelShader> tree_ps;
        ComPtr<ID3D11InputLayout> tree_layout;
    };

    /// River ribbons (E5-A10) over the terrain just drawn: same constants and textures, alpha blended (soft
    /// edges, thin far rivers fade instead of breaking up), depth tested but not written.
    void draw_rivers(ID3D11DeviceContext* ctx) {
        const UINT stride = sizeof(RiverVertex);
        const UINT offset = 0;
        ID3D11Buffer* vb = river_vb_.Get();
        ctx->IASetInputLayout(shaders_.river_layout.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(river_ib_.Get(), DXGI_FORMAT_R32_UINT, 0);
        ctx->VSSetShader(shaders_.river_vs.Get(), nullptr, 0);
        ctx->PSSetShader(shaders_.river_ps.Get(), nullptr, 0);
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(blend_alpha_.Get(), blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_test_only_.Get(), 0);
        ctx->DrawIndexed(river_index_count_, 0, 0);
        ctx->OMSetBlendState(nullptr, blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_on_.Get(), 0);
    }

    [[nodiscard]] core::Result<void> create_rivers(const RiverMesh& mesh) {
        if (mesh.indices.empty()) {
            return core::Result<void>::ok();
        }
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(mesh.vertices.size() * sizeof(RiverVertex));
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = mesh.vertices.data();
        HRESULT hr = shared_.device->CreateBuffer(&bd, &init, &river_vb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(58, "river vertex buffer creation failed", hr));
        }
        bd.ByteWidth = static_cast<UINT>(mesh.indices.size() * sizeof(std::uint32_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        init.pSysMem = mesh.indices.data();
        hr = shared_.device->CreateBuffer(&bd, &init, &river_ib_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(59, "river index buffer creation failed", hr));
        }
        river_index_count_ = static_cast<UINT>(mesh.indices.size());
        PAT_LOG_INFO(kLogCat,
                     "rivers: {} vertices, {} triangles ({:.1f} MiB)",
                     mesh.vertices.size(),
                     mesh.indices.size() / 3,
                     static_cast<double>(mesh.vertices.size() * sizeof(RiverVertex) +
                                         mesh.indices.size() * sizeof(std::uint32_t)) /
                         (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    /// Forest resources (E5-A8), only for a map with a vegetation layer: the density texture (rivers
    /// cleared), the tree models, the instance buffer written by cs_trees (one region per mesh) and the
    /// indirect draw arguments it counts into, with staging copies to read the tree count back without
    /// waiting.
    [[nodiscard]] core::Result<void> create_forest(const RiverMesh& rivers) {
        const ForestTexture tex = build_forest_texture(*map_, rivers.vertices);
        if (tex.empty()) {
            return core::Result<void>::ok();
        }
        if (auto r = make_texture<std::uint32_t>(DXGI_FORMAT_R8G8B8A8_UNORM,
                                                 tex.texels.data(),
                                                 4,
                                                 vegetation_srv_,
                                                 "vegetation texture creation failed",
                                                 tex.width,
                                                 tex.height);
            !r) {
            return r;
        }
        forest_uv_scale_[0] = 1.0f / static_cast<float>(tex.width * tex.cell);
        forest_uv_scale_[1] = 1.0f / static_cast<float>(tex.height * tex.cell);

        const TreeMeshes meshes = build_tree_meshes();
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = static_cast<UINT>(meshes.vertices.size() * sizeof(TreeVertex));
        bd.Usage = D3D11_USAGE_IMMUTABLE;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = meshes.vertices.data();
        HRESULT hr = shared_.device->CreateBuffer(&bd, &init, &tree_vb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(65, "tree vertex buffer creation failed", hr));
        }
        bd.ByteWidth = static_cast<UINT>(meshes.indices.size() * sizeof(std::uint16_t));
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        init.pSysMem = meshes.indices.data();
        hr = shared_.device->CreateBuffer(&bd, &init, &tree_ib_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(66, "tree index buffer creation failed", hr));
        }
        for (std::size_t m = 0; m < kTreeMeshCount; ++m) {
            const TreeMeshRange& range = meshes.meshes[m];
            UINT* args = &tree_args_init_[m * kArgsPerDraw];
            args[0] = range.index_count;
            args[1] = 0;  // instance count: counted by cs_trees
            args[2] = range.first_index;
            args[3] = static_cast<UINT>(range.base_vertex);
            args[4] = 0;
        }

        // Instances: one region of kTreeCapacityPerMesh per mesh; one view per region for the draws.
        constexpr UINT total = kTreeCapacityPerMesh * static_cast<UINT>(kTreeMeshCount);
        bd = {};
        bd.ByteWidth = static_cast<UINT>(kTreeInstanceBytes) * total;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        bd.StructureByteStride = static_cast<UINT>(kTreeInstanceBytes);
        hr = shared_.device->CreateBuffer(&bd, nullptr, &tree_instances_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(67, "tree instance buffer creation failed", hr));
        }
        D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
        ud.Format = DXGI_FORMAT_UNKNOWN;
        ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        ud.Buffer.NumElements = total;
        hr = shared_.device->CreateUnorderedAccessView(tree_instances_.Get(), &ud, &tree_uav_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(68, "tree instance view creation failed", hr));
        }
        for (std::size_t m = 0; m < kTreeMeshCount; ++m) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
            sd.Format = DXGI_FORMAT_UNKNOWN;
            sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sd.Buffer.FirstElement = static_cast<UINT>(m) * kTreeCapacityPerMesh;
            sd.Buffer.NumElements = kTreeCapacityPerMesh;
            hr = shared_.device->CreateShaderResourceView(tree_instances_.Get(), &sd, &tree_srvs_[m]);
            if (FAILED(hr)) {
                return core::Result<void>::err(make_error(68, "tree instance view creation failed", hr));
            }
        }

        bd = {};
        bd.ByteWidth = kTreeArgsBytes;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
        bd.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &tree_args_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(69, "tree argument buffer creation failed", hr));
        }
        ud = {};
        ud.Format = DXGI_FORMAT_R32_TYPELESS;
        ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
        ud.Buffer.NumElements = kTreeArgsBytes / 4U;
        ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
        hr = shared_.device->CreateUnorderedAccessView(tree_args_.Get(), &ud, &tree_args_uav_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(69, "tree argument view creation failed", hr));
        }
        bd = {};
        bd.ByteWidth = kTreeArgsBytes;
        bd.Usage = D3D11_USAGE_STAGING;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (ComPtr<ID3D11Buffer>& staging : tree_stats_) {
            hr = shared_.device->CreateBuffer(&bd, nullptr, &staging);
            if (FAILED(hr)) {
                return core::Result<void>::err(make_error(69, "tree statistics buffer creation failed", hr));
            }
        }
        bd = {};
        bd.ByteWidth = sizeof(ForestCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = shared_.device->CreateBuffer(&bd, nullptr, &forest_cb_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(70, "forest constant buffer creation failed", hr));
        }
        PAT_LOG_INFO(kLogCat,
                     "forest: vegetation {}x{} cells, {} tree vertices, {:.1f} MiB",
                     tex.width,
                     tex.height,
                     meshes.vertices.size(),
                     static_cast<double>(tex.texels.size() * 4U + kTreeInstanceBytes * total) /
                         (1024.0 * 1024.0));
        return core::Result<void>::ok();
    }

    /// Trees (E5-A8): cs_trees fills the instance regions of the selected tiles and counts them into the draw
    /// arguments, then one indirect draw per mesh. Opaque, depth tested and written, after the terrain.
    void draw_forest(const Frustum& frustum,
                     ID3D11DeviceContext* ctx,
                     ID3D11ShaderResourceView* const* terrain_srvs) {
        ForestCB fc{};
        for (std::size_t i = 0; i < 6; ++i) {
            fc.frustum[i][0] = frustum.planes[i].x;
            fc.frustum[i][1] = frustum.planes[i].y;
            fc.frustum[i][2] = frustum.planes[i].z;
            fc.frustum[i][3] = frustum.planes[i].w;
        }
        fc.grid[0] = kForestTileTexels;
        fc.grid[1] = static_cast<float>(kForestSlotsPerTile);
        fc.grid[2] = kTreeHeightTexels;
        fc.grid[3] = static_cast<float>(kTreeCapacityPerMesh);
        fc.lod[0] = static_cast<float>(forest_tiles_.size());
        for (std::size_t i = 0; i < forest_tiles_.size(); ++i) {
            fc.tiles[i][0] = static_cast<float>(forest_tiles_[i].x);
            fc.tiles[i][1] = static_cast<float>(forest_tiles_[i].y);
        }
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(forest_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            return;
        }
        std::memcpy(mapped.pData, &fc, sizeof(fc));
        ctx->Unmap(forest_cb_.Get(), 0);
        ctx->UpdateSubresource(tree_args_.Get(), 0, nullptr, tree_args_init_.data(), 0, 0);

        // Placement.
        ID3D11Buffer* cbs[4] = {frame_cb_.Get(), material_cb_.Get(), nullptr, forest_cb_.Get()};
        ctx->CSSetConstantBuffers(0, 4, cbs);
        ctx->CSSetShaderResources(0, kTerrainSrvCount, terrain_srvs);
        ID3D11SamplerState* samplers[1] = {sampler_.Get()};
        ctx->CSSetSamplers(0, 1, samplers);
        ID3D11UnorderedAccessView* uavs[2] = {tree_uav_.Get(), tree_args_uav_.Get()};
        ctx->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
        ctx->CSSetShader(shaders_.tree_cs.Get(), nullptr, 0);
        const UINT groups = (kForestSlotsPerTile + 7U) / 8U;
        ctx->Dispatch(groups, groups, static_cast<UINT>(forest_tiles_.size()));
        ID3D11UnorderedAccessView* no_uavs[2] = {};
        ctx->CSSetUnorderedAccessViews(0, 2, no_uavs, nullptr);
        ID3D11ShaderResourceView* no_srvs[kTerrainSrvCount] = {};
        ctx->CSSetShaderResources(0, kTerrainSrvCount, no_srvs);
        ctx->CSSetShader(nullptr, nullptr, 0);

        // Drawing: the terrain's constants and textures are still bound to the vertex and pixel stages.
        const UINT stride = sizeof(TreeVertex);
        const UINT offset = 0;
        ID3D11Buffer* vb = tree_vb_.Get();
        ctx->IASetInputLayout(shaders_.tree_layout.Get());
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(tree_ib_.Get(), DXGI_FORMAT_R16_UINT, 0);
        ctx->VSSetShader(shaders_.tree_vs.Get(), nullptr, 0);
        ctx->PSSetShader(shaders_.tree_ps.Get(), nullptr, 0);
        for (std::size_t m = 0; m < kTreeMeshCount; ++m) {
            ID3D11ShaderResourceView* srv = tree_srvs_[m].Get();
            ctx->VSSetShaderResources(kTreeSrvSlot, 1, &srv);
            ctx->DrawIndexedInstancedIndirect(tree_args_.Get(), static_cast<UINT>(m) * kArgsPerDraw * 4U);
        }
        ID3D11ShaderResourceView* none = nullptr;
        ctx->VSSetShaderResources(kTreeSrvSlot, 1, &none);

        // Keep the draw arguments of this frame for the tree count (read in last_tree_count(), never
        // waiting).
        ctx->CopyResource(tree_stats_[stats_frame_ % kTreeStatsLag].Get(), tree_args_.Get());
        stats_filled_[stats_frame_ % kTreeStatsLag] = true;
        stats_age_[stats_frame_ % kTreeStatsLag] = stats_frame_;
        ++stats_frame_;
    }

    /// Reads the newest copy of the draw arguments that the GPU has finished (never waits).
    void poll_tree_stats() const {
        std::size_t best = kTreeStatsLag;
        for (std::size_t i = 0; i < kTreeStatsLag; ++i) {
            if (stats_filled_[i] && (best == kTreeStatsLag || stats_age_[i] > stats_age_[best])) {
                best = i;
            }
        }
        for (std::size_t tries = 0; tries < kTreeStatsLag && best != kTreeStatsLag; ++tries) {
            D3D11_MAPPED_SUBRESOURCE mapped{};
            if (SUCCEEDED(shared_.context->Map(
                    tree_stats_[best].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) {
                const auto* args = static_cast<const UINT*>(mapped.pData);
                std::size_t trees = 0;
                for (std::size_t m = 0; m < kTreeMeshCount; ++m) {
                    trees += args[m * kArgsPerDraw + 1];
                }
                shared_.context->Unmap(tree_stats_[best].Get(), 0);
                last_trees_ = trees;
                return;
            }
            // Still drawing: try the next older copy.
            std::size_t older = kTreeStatsLag;
            for (std::size_t i = 0; i < kTreeStatsLag; ++i) {
                if (stats_filled_[i] && stats_age_[i] < stats_age_[best] &&
                    (older == kTreeStatsLag || stats_age_[i] > stats_age_[older])) {
                    older = i;
                }
            }
            best = older;
        }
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
        ctx->Draw(3, 0);
    }

    template <class T>
    [[nodiscard]] core::Result<void> make_texture(DXGI_FORMAT format,
                                                  const void* data,
                                                  std::uint32_t bytes_per_texel,
                                                  ComPtr<ID3D11ShaderResourceView>& srv,
                                                  const char* what,
                                                  std::uint32_t width = 0,  // 0: the map size
                                                  std::uint32_t height = 0) {
        width = width == 0 ? map_->width : width;
        height = height == 0 ? map_->height : height;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = width;
        td.Height = height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = format;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = data;
        init.SysMemPitch = width * bytes_per_texel;
        ComPtr<ID3D11Texture2D> tex;
        HRESULT hr = shared_.device->CreateTexture2D(&td, &init, &tex);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(40, what, hr));
        }
        hr = shared_.device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(41, what, hr));
        }
        return core::Result<void>::ok();
    }

    void upload_palette(const std::vector<std::uint32_t>& pal) {
        D3D11_BOX box{0, 0, 0, kPaletteWidth, palette_rows_, 1};
        shared_.context->UpdateSubresource(palette_tex_.Get(), 0, &box, pal.data(), kPaletteWidth * 4U, 0);
    }

    [[nodiscard]] core::Result<void> create_textures() {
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
        auto sky_vs_blob = compile_hlsl(source.value(), kTerrainShaderFile, "vs_sky", "vs_5_0");
        if (!sky_vs_blob) {
            return core::Result<void>::err(sky_vs_blob.error());
        }
        auto sky_ps_blob = compile_hlsl(source.value(), kTerrainShaderFile, "ps_sky", "ps_5_0");
        if (!sky_ps_blob) {
            return core::Result<void>::err(sky_ps_blob.error());
        }
        hr = shared_.device->CreateVertexShader(sky_vs_blob.value()->GetBufferPointer(),
                                                sky_vs_blob.value()->GetBufferSize(),
                                                nullptr,
                                                &next.sky_vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(56, "sky vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(sky_ps_blob.value()->GetBufferPointer(),
                                               sky_ps_blob.value()->GetBufferSize(),
                                               nullptr,
                                               &next.sky_ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(57, "sky pixel shader creation failed", hr));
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
        if (vegetation_srv_) {  // only maps with a vegetation layer have a forest to draw
            if (auto r = build_tree_shaders(source.value(), next); !r) {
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
        shaders_ = std::move(next);
        return core::Result<void>::ok();
    }

    /// Placement compute shader and the tree vertex and pixel shaders (E5-A8).
    [[nodiscard]] core::Result<void> build_tree_shaders(const std::string& source, ShaderSet& next) {
        auto cs_blob = compile_hlsl(source, kTerrainShaderFile, "cs_trees", "cs_5_0");
        if (!cs_blob) {
            return core::Result<void>::err(cs_blob.error());
        }
        auto vs_blob = compile_hlsl(source, kTerrainShaderFile, "vs_tree", "vs_5_0");
        if (!vs_blob) {
            return core::Result<void>::err(vs_blob.error());
        }
        auto ps_blob = compile_hlsl(source, kTerrainShaderFile, "ps_tree", "ps_5_0");
        if (!ps_blob) {
            return core::Result<void>::err(ps_blob.error());
        }
        HRESULT hr = shared_.device->CreateComputeShader(
            cs_blob.value()->GetBufferPointer(), cs_blob.value()->GetBufferSize(), nullptr, &next.tree_cs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(71, "tree placement shader creation failed", hr));
        }
        hr = shared_.device->CreateVertexShader(
            vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), nullptr, &next.tree_vs);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(72, "tree vertex shader creation failed", hr));
        }
        hr = shared_.device->CreatePixelShader(
            ps_blob.value()->GetBufferPointer(), ps_blob.value()->GetBufferSize(), nullptr, &next.tree_ps);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(73, "tree pixel shader creation failed", hr));
        }
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        };
        hr = shared_.device->CreateInputLayout(elements,
                                               3,
                                               vs_blob.value()->GetBufferPointer(),
                                               vs_blob.value()->GetBufferSize(),
                                               &next.tree_layout);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(74, "tree input layout creation failed", hr));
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
    ComPtr<ID3D11Buffer> river_vb_;
    ComPtr<ID3D11Buffer> river_ib_;
    UINT river_index_count_ = 0;
    // Forest (E5-A8); all null without a vegetation layer.
    ComPtr<ID3D11ShaderResourceView> vegetation_srv_;
    ComPtr<ID3D11Buffer> tree_vb_;
    ComPtr<ID3D11Buffer> tree_ib_;
    ComPtr<ID3D11Buffer> tree_instances_;
    ComPtr<ID3D11UnorderedAccessView> tree_uav_;
    std::array<ComPtr<ID3D11ShaderResourceView>, kTreeMeshCount> tree_srvs_;
    ComPtr<ID3D11Buffer> tree_args_;
    ComPtr<ID3D11UnorderedAccessView> tree_args_uav_;
    std::array<UINT, kTreeMeshCount * kArgsPerDraw> tree_args_init_{};
    std::array<ComPtr<ID3D11Buffer>, kTreeStatsLag> tree_stats_;
    std::array<bool, kTreeStatsLag> stats_filled_{};
    std::array<std::size_t, kTreeStatsLag> stats_age_{};
    std::size_t stats_frame_ = 0;
    ComPtr<ID3D11Buffer> forest_cb_;
    float forest_uv_scale_[2] = {0.0f, 0.0f};
    std::vector<ForestTile> forest_tiles_;
    std::size_t last_forest_tiles_ = 0;
    mutable std::size_t last_trees_ = 0;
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
