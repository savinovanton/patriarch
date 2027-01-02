#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/dpi.hpp"
#include "pat/engine/math.hpp"
#include "pat/engine/precipitation.hpp"
#include "pat/engine/sdf_font.hpp"
#include "pat/engine/settlements.hpp"
#include "pat/engine/sky.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/mapdata/map_data.hpp"
#include "pat/mapdata/map_places.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/roads.hpp"

#include <RmlUi/Core/RenderInterface.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace pat::engine {

/// Straight (non-premultiplied) RGBA colour, components in [0, 1].
struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

/// Screen-space rectangle in pixels (origin at the top-left corner of the render target).
struct Quad {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    Color color;
};

struct RendererDesc {
    /// Native window handle (`HWND`). Null creates an offscreen render target of `size` instead
    /// (headless tests, screenshot tools).
    void* native_window = nullptr;
    PixelSize size{1280, 720};
    bool vsync = true;
    /// Ask for the graphics API debug layer; silently skipped if it is not installed.
    bool debug_layer = false;
    /// Force the software rasterizer (WARP). Used by tests on machines without a GPU.
    bool software = false;
    /// Directory with `quad.hlsl`; when set, the shader is loaded from there and can be hot-reloaded.
    /// When empty, the copy embedded into the executable is used.
    std::filesystem::path shader_dir;
};

/// How the province layer colours the map.
enum class MapMode : std::uint8_t {
    Terrain = 0,  ///< No political colouring: just the landscape.
    Owners,       ///< One colour per province (stand-in for owners/realms).
    Mood,         ///< Red-to-green ramp (stand-in for a simulation value such as unrest).
    Random,       ///< Pseudo-random colours (debug).
    Count
};

struct MapViewDesc {
    /// World height of a full-scale height value as a fraction of the map width (vertical exaggeration).
    float relief_fraction = 0.03f;
    LodSettings lod;
    /// Rivers drawn as ribbons (E5-A10): the RVEC of the map file or mapdata::trace_rivers. Read while the
    /// view is created (the mesh is built then), not kept.
    std::span<const mapdata::River> rivers;
    /// Derived land routes (E36-T03), consumed at creation; never stored in the world or map file.
    std::span<const mapdata::RoadPolyline> roads;
    /// Settlements of the provinces (E5-A11): laid out into buildings while the view is created, not kept.
    std::span<const mapdata::SettlementSite> settlements;
    /// Optional shared procedural architecture (E36-T11). Empty preserves the original A11 atlas.
    std::optional<CitySilhouetteDesc> city_silhouette;
    /// Named procedural building plans, consumed when the view is created (E36-T12).
    std::span<const mapdata::CityLandmark> landmarks;
    /// Reserve worst-case visible tree capacity only for close, locked capture shots.
    bool lock_scenery = false;
    /// Optional tiling oak image for the desk outside the physical map sheet. Empty preserves the
    /// ordinary landscape/capture background. A missing image also keeps that background.
    std::filesystem::path desk_texture;
};

/// Per-frame inputs of the map renderer.
/// Lighting of the landscape (ADR-0003 phase P2): one directional sun, a sky ambient, soft shadows cast by
/// the relief itself (ray marched through the height texture) and distance haze.
struct MapLighting {
    float sun_azimuth_deg = 315.0f;   ///< Where the sun is, clockwise from north (315 = north-west).
    float sun_elevation_deg = 38.0f;  ///< Height of the sun above the horizon.
    float shadow_strength = 0.85f;    ///< 0 = no shadows, 1 = fully dark shadows.
    int shadow_steps = 24;            ///< Ray march steps per pixel; 0 switches terrain shadows off.
    float haze = 1.0f;                ///< Distance haze scale; 0 = clear air.
    // E5-A5: sky and golden hour. The defaults leave the picture exactly as it was before they existed.
    float sun_intensity =
        1.0f;          ///< Multiplies the colour of the sunlight (the warmth still follows the elevation).
    bool sky = false;  ///< Draw the sky gradient beyond the map edge (instead of the flat clear colour).
    float sky_gold = 1.0f;     ///< Strength of the gold cloud band on the sunset side of the sky (0..1).
    bool custom_haze = false;  ///< Use `haze_rgb` instead of the haze colour derived from the sun elevation.
    float haze_rgb[3] = {0.0f, 0.0f, 0.0f};  ///< Haze and horizon colour (before grading), see SkyPalette.
};

/// The "golden hour" of the reference concept: the sun low (13.5 degrees) in the north-east, that is behind
/// the map and to the right, so the relief throws long soft shadows towards the viewer; warm light, a
/// grey-green haze that is the colour of the horizon, and a gold cloud band in the sky above it.
[[nodiscard]] inline MapLighting golden_hour_lighting() noexcept {
    MapLighting light;
    light.sun_azimuth_deg = 50.0f;
    light.sun_elevation_deg = 13.5f;
    light.shadow_strength = 0.45f;  // the concept's shadow is only about 8 % darker than the light
    light.shadow_steps = 24;
    light.haze = 1.0f;
    light.sun_intensity = 1.2f;
    light.sky = true;
    light.custom_haze = true;
    light.haze_rgb[0] = kGoldenHourSky.horizon[0];
    light.haze_rgb[1] = kGoldenHourSky.horizon[1];
    light.haze_rgb[2] = kGoldenHourSky.horizon[2];
    return light;
}

/// Painterly art direction of the landscape (E5 #269, docs/dev/map-art-direction.md): a season palette,
/// colour grading and a vignette, all done in the terrain pixel shader (no extra pass). The defaults leave
/// the picture exactly as it was before the style existed.
struct MapStyle {
    float winter =
        0.0f;  ///< 0 = summer palette, 1 = winter 1703: snow-beige fields, dark conifers, warm-grey haze.
               ///< Between the two: thaw and first snow. Also eases the grading from summer to winter.
    float autumn =
        0.0f;            ///< 0..1 golden-brown tint of the summer palette (meadows turn ochre, forest amber).
    float grade = 0.0f;  ///< Colour grading strength: exposure, soft shoulder, split toning, desaturation.
    float vignette = 0.0f;  ///< Darkening of the screen edges (0 = none).
    bool borders =
        false;  ///< Painted borders: smooth thin ink lines, gold contour and fill of the selected province.
    /// Painterly details (E5-A6), 0 = none .. 1 = full: long wind-swept strokes and swirls on snow (a lighter
    /// brush texture on bare ground), broad colour variations and footprint filtering of small details.
    float painterly = 0.0f;
    /// Capture depth of field (E36-T16), 0 = off .. 1 = full softening behind the center of focus.
    float capture_dof = 0.0f;
    /// Direction the wind blows towards, degrees clockwise from north. Snow strokes run along it (on slopes
    /// they turn along the contour lines), and the animation of the canopy and clouds follows it.
    float wind_azimuth_deg = 60.0f;
    /// Tree sway amplitude (E36-T05), 0 = still .. 1 = full; uses the forest instances and frame time.
    float wind = 0.0f;
    /// Wind-driven clouds and their shadows, 0 = none .. 1 = full. Zooming in leaves just shadows.
    float clouds = 0.0f;
    /// Farmland in strips near the camera (E5-A9), 0 = none .. 1 = full: patches of the three-field rotation
    /// on the plains, ploughed in strips along a hash of the patch or the contour lines; green and yellow in
    /// summer, stubble and ploughland in autumn, a faint ochre trace of the furrows under the snow.
    float farmland = 0.0f;
    /// Settlement outskirts (E36-T04): strips, fences, hay and gardens. Low quality suppresses them.
    float outskirts = 0.0f;
    /// Rivers and ice (E5-A10), 0 = none .. 1 = full: river ribbons (steel-grey water, flow streaks near the
    /// camera); with the winter factor ice floes along the banks, then rivers and lakes frozen over and fast
    /// ice along northern coasts.
    float rivers = 0.0f;
    /// River traffic (E36-T08), 0 = off .. 1 = full size. Needs visible, unfrozen river ribbons.
    float vessels = 0.0f;
    /// Terrain ribbons for tracts and trails (E36-T03); 0 preserves the original frame.
    /// Packed snow ruts in winter, thaw mud in spring, dusty earth in summer.
    float roads = 0.0f;
    float road_crossings = 1.0f;  ///< Seasonal ford details, scaled by the road and river strengths.
    float road_traffic = 1.0f;    ///< Decorative carts, pedestrians and herds on visible roads.
    /// Forest (E5-A8), 0 = none .. 1 = full: instanced spruces, pines and birches by the densities of the
    /// vegetation layer near the camera, painted as a forest colour further away; birches turn gold in autumn
    /// and bare in winter, snow lies on the conifers. Needs a map with a vegetation layer
    /// (MapData::vegetation).
    float forest = 0.0f;
    /// Draw distance of the trees, 1 = default (they end where they would be about 5 px high); below 1 fewer
    /// trees and less GPU time (quality presets), above 1 more.
    float forest_range = 1.0f;
    /// Distant forest crown relief and silhouette (E36-T10), 0 = A8 forest alone, 1 = full.
    /// Fades in as the trees shrink and shares the forest strength and vegetation layer.
    float far_forest = 0.0f;
    /// Settlements (E5-A11), 0 = none .. 1 = full: izbas, churches, mills, kremlins and ostrog walls as
    /// procedural models near the camera, a marker of each town further away. Needs MapViewDesc::settlements.
    float settlements = 0.0f;
    /// Chimney smoke (E5-A12), 0 = none .. 1 = full: soft puffs from the izbas near the camera, more of them
    /// and bolder in winter, drifting with the wind. Needs settlements.
    float smoke = 0.0f;
    /// Mist and steam over rivers and lakes (E5-A12), 0 = none .. 1 = full: flat soft patches near the
    /// camera, strongest with the sun low (morning, evening), by the season. Needs rivers or a lake.
    float mist = 0.0f;
    /// Seasonal bird flocks (E36-T07), 0 = off .. 1 = full flock size.
    float birds = 0.0f;
    /// Distance degradation (E5-A13), 1 = default: scales how far from the camera the buildings of the
    /// settlements, the chimney smoke and the mist are drawn (they end where they would be about 3 px high);
    /// below 1 they vanish sooner. Set by the quality presets (map_quality.hpp).
    float detail_range = 1.0f;
    /// Camera-near seasonal particles (E36-T06), 0 = off .. 1 = full opacity.
    float precipitation = 0.0f;
    /// Low quality draws exactly half of each season's particles.
    bool half_precipitation_density = false;
};

/// The reference look of the new design (winter terrain concept of board 01): everything on.
[[nodiscard]] inline MapStyle winter_style_1703() noexcept {
    MapStyle style;
    style.winter = 1.0f;
    style.grade = 1.0f;
    style.vignette = 0.35f;
    style.borders = true;
    style.painterly = 1.0f;
    style.wind = 1.0f;
    style.clouds = 1.0f;
    style.farmland = 1.0f;
    style.outskirts = 1.0f;
    style.rivers = 1.0f;
    style.vessels = 1.0f;
    style.roads = 1.0f;
    style.forest = 1.0f;
    style.far_forest = 1.0f;
    style.settlements = 1.0f;
    style.smoke = 1.0f;
    style.mist = 1.0f;
    style.birds = 1.0f;
    style.precipitation = 1.0f;
    return style;
}

/// The same look for a season (E5-A4): `winter` and `autumn` come from the game date
/// (pat::game::season_look).
[[nodiscard]] inline MapStyle seasonal_style(float winter, float autumn) noexcept {
    MapStyle style = winter_style_1703();
    style.winter = winter;
    style.autumn = autumn;
    return style;
}

struct MapFrame {
    Mat4 view_proj = Mat4::identity();
    Vec3 eye;
    float zoom_fraction = 1.0f;  ///< 0 = fully zoomed in, 1 = fully zoomed out; scales the political tint.
    std::uint16_t hovered = 0;   ///< Province under the cursor (0 = none).
    std::uint16_t selected = 0;  ///< Selected province (0 = none).
    float time_s = 0.0f;  ///< Animation timeline in seconds; in capture mode it comes from the frame index.
    MapLighting light;
    MapStyle style;
    PrecipitationKind precipitation_kind = PrecipitationKind::Snow;
    std::int32_t weather_day = 0;  ///< Julian calendar day since 1700-01-01, for weather and landmarks.
    bool capture_mode = false;     ///< Use stable placement order for translucent smoke and mist.
    /// Fixed reference for model detail and visibility during one short moving shot.
    std::optional<Vec3> scenery_eye;
};

/// The volumetric landscape with the province layer draped over it (ADR-0003, phase P1).
/// A view must not outlive the renderer that created it; draw it between begin_frame() and end_frame().
class IMapView {
public:
    virtual ~IMapView() = default;

    /// Switches the palette used for the province layer; no geometry is rebuilt.
    virtual void set_mode(MapMode mode) = 0;
    [[nodiscard]] virtual MapMode mode() const = 0;

    /// Replaces the colours of a map mode with values derived from the simulation (ADR-0003: palettes are
    /// updated from snapshots, only when something changed). `colors[id]` is the RGBA8 colour of province
    /// `id` (red in the lowest byte, alpha 255); index 0 is unused. Shorter spans keep the remaining
    /// entries unchanged. The new colours show immediately if `mode` is the current one.
    virtual void set_palette(MapMode mode, std::span<const std::uint32_t> colors) = 0;

    /// Background polities (E5-A15, ADR-0004 section 4): `colors[id]` is RGBA8 per province (red in the
    /// lowest byte, index 0 unused). Alpha 0 is a province of the game (the default); alpha k > 0 makes the
    /// province part of background polity k with the colour rgb: every map mode fades it, the political modes
    /// tint it with that colour muted, and the borders run around the whole polity (a state border, none
    /// between its provinces). The caller keeps such provinces out of hover and selection. Shorter spans
    /// leave the rest 0.
    virtual void set_backdrop(std::span<const std::uint32_t> colors) { (void)colors; }

    virtual void draw(const MapFrame& frame) = 0;

    [[nodiscard]] virtual const TerrainGeometry& geometry() const = 0;
    /// Number of terrain nodes drawn by the last draw() call.
    [[nodiscard]] virtual std::size_t last_node_count() const = 0;
    /// Forest tiles (E5-A8) the last draw() call filled with trees (0 without forest).
    [[nodiscard]] virtual std::size_t last_forest_tile_count() const { return 0; }
    /// Trees drawn in a recent frame (read back from the GPU a few frames late, without waiting); 0 while
    /// unknown or without forest.
    [[nodiscard]] virtual std::size_t last_tree_count() const { return 0; }
    /// Building sites (buildings and markers) of the settlements the view was created with (E5-A11).
    [[nodiscard]] virtual std::size_t settlement_site_count() const { return 0; }
    /// Buildings and markers the last draw() calls drew, read back a few frames late; 0 when unknown or
    /// without settlements.
    [[nodiscard]] virtual std::size_t last_building_count() const { return 0; }
    /// Rebuilds the terrain shader if its source changed on disk (development hot reload).
    virtual bool reload_shaders_if_changed() = 0;
};

/// One glyph to draw: its geometry (screen pixels + atlas coordinates), fill colour and outline colour.
struct TextQuad {
    TextQuadGeometry geometry;
    Color color{1, 1, 1, 1};
    Color outline{0, 0, 0, 1};
    /// A positive value draws a soft text underlay with this fraction of its width fading at each end.
    float underlay_fade = 0.0f;
    /// Unit vector along the glyph baseline. Rotate about the centre, preserving the atlas UVs.
    float axis_x = 1.0f;
    float axis_y = 0.0f;
};

/// Shape of the halo (the "outline" colour of a TextQuad) around the glyphs, in fractions of the font size.
/// A negative width keeps the renderer's default: a crisp outline of about 0.08 em.
struct TextHalo {
    float width_em = -1.0f;  ///< solid part: distance from the glyph edge where the halo is fully opaque
    float softness_em =
        0.0f;  ///< extra distance over which the halo fades out (dark ink on a light underlay)
};

/// Draws SDF text quads (E3-T05) with a fill and an outline; created for one atlas.
class ITextRenderer {
public:
    virtual ~ITextRenderer() = default;
    /// Sets the halo shape for the next draw() calls.
    virtual void set_halo(const TextHalo& halo) { (void)halo; }
    /// Draws the glyph quads in order with alpha blending, between begin_frame() and end_frame().
    virtual void draw(std::span<const TextQuad> quads) = 0;
};

struct FrameStats {
    std::uint32_t draw_calls = 0;
    std::uint32_t quads = 0;
};

/// Rendering backend interface (ADR-0001). Nothing from the underlying graphics API appears here.
/// All methods must be called from the thread that created the renderer.
class IRenderer {
public:
    virtual ~IRenderer() = default;

    /// Resizes the swapchain (or offscreen target). Zero-sized (minimized) windows are allowed.
    virtual void resize(PixelSize size) = 0;
    [[nodiscard]] virtual PixelSize size() const = 0;

    /// Starts a frame and clears the target. Returns false if the frame must be skipped
    /// (zero-sized target, lost device); in that case do not call the other frame methods.
    [[nodiscard]] virtual bool begin_frame(const Color& clear) = 0;
    /// Draws filled rectangles in submission order with alpha blending.
    virtual void draw_quads(std::span<const Quad> quads) = 0;
    /// Copies the current target to RGBA8 pixels (row-major, top row first). Call between the last
    /// draw and end_frame(). Slow; for tests and screenshots only.
    [[nodiscard]] virtual std::vector<std::uint8_t> capture() = 0;
    /// Finishes the frame and submits it for presentation (or flushes an offscreen target).
    /// Returns false without an active frame or when presentation fails. A non-failing status from
    /// an invisible/occluded window still counts as accepted; this does not promise screen visibility.
    /// Callers that do not need a presentation barrier may ignore the result.
    virtual bool end_frame() = 0;

    virtual void set_vsync(bool enabled) = 0;
    [[nodiscard]] virtual bool vsync() const = 0;

    /// Recompiles the shader if its source file changed on disk. Returns true if a new shader is now
    /// active; on a compile error the previous shader stays in use and the error is logged.
    virtual bool reload_shaders_if_changed() = 0;
    /// Incremented every time a shader was (re)built successfully, starting at 1.
    [[nodiscard]] virtual std::uint32_t shader_generation() const = 0;

    /// Named GPU debug regions shown in RenderDoc/PIX captures.
    virtual void push_marker(std::string_view name) = 0;
    virtual void pop_marker() = 0;

    [[nodiscard]] virtual std::string_view backend_name() const = 0;
    [[nodiscard]] virtual std::string_view adapter_name() const = 0;
    [[nodiscard]] virtual const FrameStats& last_frame_stats() const = 0;

    /// GPU time of a recent frame (begin_frame to end_frame) in milliseconds, measured with timestamp
    /// queries a few frames late; negative while unavailable.
    [[nodiscard]] virtual float last_gpu_ms() const = 0;
    /// Video memory currently used by this process on the adapter, in MiB (0 when unknown).
    [[nodiscard]] virtual float gpu_memory_mb() const = 0;

    /// Creates the RmlUi render interface that draws into this renderer's current target (E3-T06). Draw UI
    /// between begin_frame() and end_frame(); the interface must not outlive the renderer.
    [[nodiscard]] virtual core::Result<std::unique_ptr<Rml::RenderInterface>>
    create_ui_render_interface() = 0;

    /// Uploads an SDF atlas and returns a renderer for text drawn with it. Must not outlive this renderer.
    [[nodiscard]] virtual core::Result<std::unique_ptr<ITextRenderer>>
    create_text_renderer(const SdfAtlas& atlas) = 0;

    /// Uploads the map layers to the GPU and returns a view that draws them.
    [[nodiscard]] virtual core::Result<std::unique_ptr<IMapView>>
    create_map_view(const mapdata::MapData& map, const MapViewDesc& desc) = 0;
};

/// Creates the renderer for the current platform (Direct3D 11 on Windows).
[[nodiscard]] core::Result<std::unique_ptr<IRenderer>> create_renderer(const RendererDesc& desc);

}  // namespace pat::engine
