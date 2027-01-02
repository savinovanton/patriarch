// Engine spike application (E3).
//   T01: window, input, DPI, fixed-step logic + free render loop, FPS.
//   T02: Direct3D 11 renderer behind IRenderer.
//   T04: volumetric map: CDLOD terrain, province layer with borders, orbit camera, picking, map modes.
// Later tasks add labels and RmlUi on top of this loop.
//
// Controls: left drag = pan (click = select province), right drag = rotate/tilt, wheel = zoom to cursor,
// WASD/arrows = move, Q/E = rotate, 1-4 = map mode (terrain / owners / mood / random),
// V = vsync, F5 = reload shaders, F11 = fullscreen, Esc = quit.

#include "live_event_demo.hpp"
#include "campaign_shortcuts.hpp"
#include "launch_sequence.hpp"
#include "pause_session.hpp"
#include "army_windows.hpp"
#include "treasury_windows.hpp"
#include "council_dialog.hpp"
#include "crisis_windows.hpp"
#include "feud_toasts.hpp"
#include "journal_session.hpp"
#include "relation_dialog.hpp"
#include "marriage_windows.hpp"
#include "pause_smoke.hpp"
#include "succession_cards.hpp"

#include "pat/content/capture_content.hpp"
#include "pat/content/city_landmark_content.hpp"
#include "pat/content/credits_content.hpp"
#include "pat/content/history_map.hpp"
#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/province_bindings.hpp"
#include "pat/content/settlement_sites.hpp"
#include "pat/content/road_network.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/core/log.hpp"
#include "pat/core/path_utf8.hpp"
#include "pat/core/png_writer.hpp"
#include "pat/core/profile.hpp"
#include "pat/data/content_source.hpp"
#include "pat/engine/camera.hpp"
#include "pat/engine/dpi.hpp"
#include "pat/engine/map_quality.hpp"
#include "pat/engine/png_file.hpp"
#include "pat/engine/frame_clock.hpp"
#include "pat/engine/sky.hpp"
#include "pat/engine/map_labels.hpp"
#include "pat/engine/menu_music.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/engine/ui.hpp"
#include "pat/engine/window.hpp"
#include "pat/mapdata/geo_projection.hpp"
#include "pat/mapdata/map_format.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/rivers.hpp"
#include "pat/mapdata/province_layer.hpp"
#include "pat/mapdata/vegetation.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/campaign_views.hpp"
#include "pat/game/ai_view.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/marriage_view.hpp"
#include "pat/game/menu_campaign.hpp"
#include "pat/game/capture_path.hpp"
#include "pat/game/court_spending_view.hpp"
#include "pat/game/credits_view.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/map_overview.hpp"
#include "pat/game/menu_restore.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/game/save_service.hpp"
#include "pat/game/province_view.hpp"
#include "pat/game/season.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/game/character_education.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/house_council.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/marriage_rules.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/demo_scenario.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/runner.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/events/dev_console.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/ui/explanation.hpp"
#include "pat/ui/character_window.hpp"
#include "pat/ui/family_tree_window.hpp"
#include "pat/ui/house_council_window.hpp"
#include "pat/ui/agenda_panel.hpp"
#include "pat/ui/ai_window.hpp"
#include "pat/ui/component_gallery.hpp"
#include "pat/ui/credits_window.hpp"
// The court dialogs (UI-D16) join the teaser scenes once they are on main; until then the scenes work without them.
#if __has_include("pat/ui/court_dialogs.hpp")
#include "pat/ui/court_dialogs.hpp"
#define PAT_SPIKE_HAS_COURT_DIALOGS 1
#endif
#include "pat/ui/event_window.hpp"
#include "pat/ui/goal_window.hpp"
#include "pat/ui/hud_window.hpp"
#include "pat/ui/map_overlays.hpp"
#include "pat/ui/menu.hpp"
#include "pat/ui/province_window.hpp"
#include "pat/ui/settings_file.hpp"
#include "pat/ui/summary_window.hpp"
#include "pat/ui/theme.hpp"
#include "pat/ui/time_bar.hpp"
#include "pat/ui/tooltip_manager.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_timer.h>

#ifdef _WIN32
#include <windows.h>

#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <future>
#include <optional>
#include <fstream>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "teaser_scene.hpp"

#ifndef PATRIARCH_SPIKE_FONT_DIR
#define PATRIARCH_SPIKE_FONT_DIR ""
#endif
#ifndef PATRIARCH_SPIKE_ICONS_DIR
#define PATRIARCH_SPIKE_ICONS_DIR ""
#endif
#ifndef PATRIARCH_SPIKE_UI_DIR
#define PATRIARCH_SPIKE_UI_DIR ""
#endif

#ifndef PATRIARCH_SPIKE_SHADER_DIR
#define PATRIARCH_SPIKE_SHADER_DIR ""
#endif

namespace {

constexpr int kScancode1 = 30;
constexpr int kScancodeV = 25;
constexpr int kScancodeL = 15;
constexpr int kScancodeN = 17;
constexpr int kScancodeF5 = 62;
constexpr int kScancodeF6 = 63;  // developer-only dynasty AI inspector
constexpr int kScancodeM = 16;
constexpr int kScancodeW = 26;
constexpr int kScancodeA = 4;
constexpr int kScancodeS = 22;
constexpr int kScancodeD = 7;
constexpr int kScancodeQ = 20;
constexpr int kScancodeE = 8;
constexpr int kScancodeRight = 79;
constexpr int kScancodeLeft = 80;
constexpr int kScancodeDown = 81;
constexpr int kScancodeUp = 82;
constexpr std::uint64_t kSimulationSeed = 1;
constexpr std::int64_t kReloadPollNs = 200'000'000;

enum class ScenarioKind { Demo, M1, Dynasty, Succession, Campaign };

struct SaveFrameBenchOptions {
    std::filesystem::path input;
    std::filesystem::path output;
};

struct Options {
    std::int64_t max_frames = -1;  // -1: run until closed
    bool windowed = false;         // --windowed: keep the launch scene and game in a window
    bool hidden = false;           // hidden window + offscreen software renderer (headless smoke run)
    bool no_vsync = false;
    float user_ui_scale = 1.0f;    // multiplies the OS display scale (--ui-scale 2 to test 200%)
    bool ui_scale_given = false;   // --ui-scale beats the saved setting
    std::filesystem::path user_dir;  // --user-dir: where settings.pd and saves/ live (default: SDL_GetPrefPath)
    bool demo_tooltip = false;     // open nested tooltips on the first skill (for --shot)
    bool no_ui = false;            // do not create the RmlUi demo overlay
    int start_mode = 1;            // --mode N: initial map mode (0 terrain, 1 owners, 2 mood, 3 random)
    pat::engine::MapLighting light;  // --sun AZ,EL  --shadows N  --haze X  --lighting default|golden
    pat::engine::MapLighting golden_light;  // the golden hour preset with the explicit --sun/--shadows/--haze applied
    int lighting_mode = 0;                  // 0 = by style (golden with the winter look), 1 = default, 2 = golden hour
    bool sun_set = false, shadows_set = false, haze_set = false;  // explicit flags win over the golden-hour preset
    std::string capital;  // --capital KEY: province key of the capital (settlement rank, E5-A11)
    pat::engine::MapStyle style = pat::engine::winter_style_1703();  // --style and per-layer overrides
    std::optional<float> capture_dof;  // --capture-dof: overrides the preset's strength in capture
    bool capture_style_winter = false;  // explicit --style winter keeps its date over capture presets
    bool season_follows_date = true;  // palette and grading follow the date (E5-A4); off with --style off
    bool date_set = false;            // --date YYYY-MM-DD / --season NAME: a fixed date instead of the simulation's
    pat::sim::Date date_override;     // (screenshots; also drives the season badge and the sun's day of the year)
    float time_hour = -1.0f;         // --time H: sun position for this solar hour (0..24) instead of --sun
    float day_seconds = 0.0f;        // --day-seconds N: real seconds per day-night cycle (0 = no cycle; key N toggles)
    bool gallery_tips = false;     // --gallery-tips: open the tooltip page of the gallery
    bool gallery = false;          // --gallery: the page of the shared UI components over everything
    bool no_hud = false;           // do not create the heads-up display (F4 toggles it)
    bool live_event = false;
    bool live_event_smoke = false;
    bool menu_restore_smoke = false;
    bool pause_save_smoke = false;
    bool event = false;            // --event: the window of an important event (placeholder, UI-D07) over the map
    int menu = 0;                  // --menu: start menu over everything (1 with user saves, 2 --menu-first, 3 --menu-overview)
    std::string menu_screen;       // --menu-screen NAME: the screen the menu opens at (screenshots; see open_menu_screen)
    bool no_labels = false;        // no map labels
    bool polities = true;          // --polities on|off: neighbours of 1703 as a background (E5-A15, zoned maps)
    int offscreen_w = 0;           // --offscreen WxH: render to an offscreen target on the real GPU (measurements)
    int offscreen_h = 0;
    bool no_sim = false;           // do not run the simulation thread
    bool sim_speed_set = false;
    int sim_speed = 2;             // initial game speed: 0 = paused, 1-5, 6 = as fast as possible
    int quality = -1;              // --quality low|medium|high (E5-A13); -1 = the saved setting (medium offscreen)
    int shadow_level = -1;         // --shadow-level off|low|medium|high; -1 = the saved setting (medium offscreen)
    bool bench = false;            // scripted camera path, prints frame statistics, then exits
    std::int64_t bench_frames = 900;
    std::optional<SaveFrameBenchOptions> bench_save;
    std::string shot_file;         // render a few frames, save a PNG screenshot and exit
    // Capture mode (E5-A14, docs/dev/capture-howto.md): clean reproducible frames for store pages and trailers.
    bool capture = false;          // --capture (--press): no overlays, no UI unless asked, fixed time step, paused world
    int ui_mode = -1;              // --ui on|off: -1 = by mode (off in capture mode)
    int labels_mode = -1;          // --labels on|off: -1 = by mode (the test labels of the demo map are off in capture mode)
    std::string shot_preset;       // --shot-preset NAME: one preset of data/capture, saved to --shot FILE or the capture directory
    std::string capture_set;       // --capture-set NAMES|all: a batch of presets in one run (one PNG each)
    std::string flythrough;        // --flythrough NAME|A,B,C: a camera flight, a PNG sequence
    std::string ui_scene;          // --ui-scene NAME|a,b,c|all: teaser scenes, real windows over the map (capture-howto section 8)
    int ui_samples = 2;  // --ui-samples N: draws blended into one frame of a scene (temporal supersampling)
    std::string lang;              // --lang CODE: the language of the interface (en reads apps/spike/teaser-data, no fallback to ru)
    bool list_presets = false;     // --list-presets: print the presets and flights, exit
    int capture_fps = 60;          // --fps N: frame rate of a flight (frames are stepped by 1/N s, not by the real clock)
    float capture_seconds = -1.0f; // --seconds N: length of a flight (default: the one of the flight, else 10)
    std::filesystem::path capture_dir = "capture";  // --capture-dir DIR: where the files go
    int warmup_frames = 12;        // --warmup N: frames drawn before a shot is saved (streaming, shaders)
    int settle_frames = 1;         // --settle N: extra draws before every saved frame of a flight
    int subframes = 1;             // --subframes N: motion blur by temporal supersampling (N draws averaged per frame)
    bool lock_scenery = false;     // keep close-shot tree and building models fixed as the camera moves
    float shutter = 0.5f;          // --shutter X: the shutter is open for X of a frame interval (0.5 = 180 degrees)
    std::filesystem::path capture_log;  // --capture-log FILE: CSV with the camera of every frame of a flight
    int select_id = 0;             // --select ID: start with this province selected (for --shot)
    float view_fx = 0.5f, view_fy = 0.5f, view_dist = -1.0f, view_yaw = 0.0f;  // --view start camera
    float view_tilt_deg = 0.0f;    // --tilt DEG: tilt bias of the start camera (negative = towards the horizon; for sky shots)
    ScenarioKind scenario = ScenarioKind::Demo;
    std::filesystem::path data_root = PATRIARCH_M1_DATA_DIR;
    bool dev = false;              // F6 dynasty AI inspector, plus definition reload for the M1 demo
    std::string map_file;          // load a map (PMD1 or a PMD2 set) instead of generating one
    bool gen_size_set = false;
    bool provinces_set = false;
    std::uint32_t gen_width = 8192;
    std::uint32_t gen_height = 4096;
    std::uint32_t provinces = 400;
};

float parse_style_strength(const char* text) {
    const std::string_view value = text;
    return value == "off" ? 0.0f : value == "on" ? 1.0f : static_cast<float>(std::atof(text));
}

bool parse_options(int argc, char** argv, Options& out) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--frames" && i + 1 < argc) {
            out.max_frames = std::atoll(argv[++i]);
        } else if (arg == "--windowed") {
            out.windowed = true;
        } else if (arg == "--hidden") {
            out.hidden = true;
        } else if (arg == "--no-vsync") {
            out.no_vsync = true;
        } else if (arg == "--ui-scale" && i + 1 < argc) {
            out.user_ui_scale = static_cast<float>(std::atof(argv[++i]));
            out.ui_scale_given = true;
        } else if (arg == "--user-dir" && i + 1 < argc) {
            out.user_dir = std::filesystem::u8path(argv[++i]);
        } else if (arg == "--demo-tooltip") {
            out.demo_tooltip = true;
        } else if (arg == "--offscreen" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%dx%d", &out.offscreen_w, &out.offscreen_h) != 2 || out.offscreen_w < 64 ||
                out.offscreen_h < 64) {
                std::fprintf(stderr, "--offscreen expects WIDTHxHEIGHT, e.g. 3840x2160\n");
                return false;
            }
        } else if (arg == "--no-sim") {
            out.no_sim = true;
        } else if (arg == "--sim-speed" && i + 1 < argc) {
            out.sim_speed = std::clamp(std::atoi(argv[++i]), 0, 6);
            out.sim_speed_set = true;
        } else if (arg == "--mode" && i + 1 < argc) {
            out.start_mode = std::clamp(std::atoi(argv[++i]), 0, 3);
        } else if (arg == "--sun" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f", &out.light.sun_azimuth_deg, &out.light.sun_elevation_deg) != 2) {
                std::fprintf(stderr, "--sun expects AZIMUTH,ELEVATION in degrees, e.g. 315,38\n");
                return false;
            }
        } else if (arg == "--time" && i + 1 < argc) {
            out.time_hour = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0f, 24.0f);
        } else if (arg == "--day-seconds" && i + 1 < argc) {
            out.day_seconds = std::max(0.0f, static_cast<float>(std::atof(argv[++i])));
        } else if (arg == "--quality" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            out.quality = value == "low" ? 0 : value == "medium" ? 1 : value == "high" ? 2 : -2;
            if (out.quality < 0) {
                std::fprintf(stderr, "--quality must be low, medium or high\n");
                return false;
            }
        } else if (arg == "--shadow-level" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            out.shadow_level = value == "off" ? 0 : value == "low" ? 1 : value == "medium" ? 2 : value == "high" ? 3 : -2;
            if (out.shadow_level < 0) {
                std::fprintf(stderr, "--shadow-level must be off, low, medium or high\n");
                return false;
            }
        } else if (arg == "--shadows" && i + 1 < argc) {
            out.light.shadow_steps = std::max(0, std::atoi(argv[++i]));
            out.shadows_set = true;
        } else if (arg == "--haze" && i + 1 < argc) {
            out.light.haze = static_cast<float>(std::atof(argv[++i]));
            out.haze_set = true;
        } else if (arg == "--lighting" && i + 1 < argc) {
            const std::string_view lighting = argv[++i];
            if (lighting == "default") {
                out.lighting_mode = 1;
            } else if (lighting == "golden") {
                out.lighting_mode = 2;
            } else {
                std::fprintf(stderr, "--lighting must be default or golden\n");
                return false;
            }
        } else if (arg == "--style" && i + 1 < argc) {
            const std::string_view style = argv[++i];
            out.capture_style_winter = style == "winter";
            if (style == "off") {
                out.style = pat::engine::MapStyle{};
                out.season_follows_date = false;
            } else if (style == "winter" || style == "auto") {
                // "winter" is the full art style pinned to winter (as before the seasons existed); "auto" follows
                // the date of the game.
                out.style = pat::engine::winter_style_1703();
                out.season_follows_date = true;
                out.date_set = style == "winter";
                out.date_override = pat::game::season_sample_date(pat::ui::Season::Winter, 1703);
            } else {
                std::fprintf(stderr, "--style must be off, winter or auto\n");
                return false;
            }
        } else if (arg == "--season" && i + 1 < argc) {
            const std::string_view name = argv[++i];
            using pat::ui::Season;
            if (name == "auto") {
                out.date_set = false;
            } else if (name == "winter" || name == "spring" || name == "summer" || name == "autumn") {
                const Season season = name == "winter"   ? Season::Winter
                                      : name == "spring" ? Season::Spring
                                      : name == "summer" ? Season::Summer
                                                         : Season::Autumn;
                out.date_set = true;
                out.date_override = pat::game::season_sample_date(season, 1703);
            } else {
                std::fprintf(stderr, "--season must be auto, winter, spring, summer or autumn\n");
                return false;
            }
        } else if (arg == "--date" && i + 1 < argc) {
            int y = 0;
            int m = 0;
            int d = 0;
            if (std::sscanf(argv[++i], "%d-%d-%d", &y, &m, &d) != 3 || !pat::sim::Date::is_valid_ymd(y, m, d)) {
                std::fprintf(stderr, "--date expects a valid Julian date YYYY-MM-DD\n");
                return false;
            }
            out.date_set = true;
            out.date_override = pat::sim::Date::from_ymd(y, m, d);
        } else if (arg == "--grade" && i + 1 < argc) {
            out.style.grade = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--vignette" && i + 1 < argc) {
            out.style.vignette = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--borders" && i + 1 < argc) {
            out.style.borders = std::string_view(argv[++i]) != "off";
        } else if (arg == "--painterly" && i + 1 < argc) {
            out.style.painterly = parse_style_strength(argv[++i]);
        } else if (arg == "--capture-dof" && i + 1 < argc) {
            out.capture_dof = parse_style_strength(argv[++i]);
        } else if (arg == "--vessels" && i + 1 < argc) {
            out.style.vessels = parse_style_strength(argv[++i]);
        } else if (arg == "--roads" && i + 1 < argc) {
            out.style.roads = parse_style_strength(argv[++i]);
        } else if (arg == "--road-crossings" && i + 1 < argc) {
            out.style.road_crossings = parse_style_strength(argv[++i]);
        } else if (arg == "--road-traffic" && i + 1 < argc) {
            out.style.road_traffic = parse_style_strength(argv[++i]);
        } else if (arg == "--rivers" && i + 1 < argc) {
            out.style.rivers = parse_style_strength(argv[++i]);
        } else if (arg == "--outskirts" && i + 1 < argc) {
            out.style.outskirts = parse_style_strength(argv[++i]);
        } else if (arg == "--farmland" && i + 1 < argc) {
            out.style.farmland = parse_style_strength(argv[++i]);
        } else if (arg == "--forest" && i + 1 < argc) {
            out.style.forest = parse_style_strength(argv[++i]);
        } else if (arg == "--far-forest" && i + 1 < argc) {
            out.style.far_forest = parse_style_strength(argv[++i]);
        } else if (arg == "--settlements" && i + 1 < argc) {
            out.style.settlements = parse_style_strength(argv[++i]);
        } else if (arg == "--smoke" && i + 1 < argc) {
            out.style.smoke = parse_style_strength(argv[++i]);
        } else if (arg == "--mist" && i + 1 < argc) {
            out.style.mist = parse_style_strength(argv[++i]);
        } else if (arg == "--birds" && i + 1 < argc) {
            out.style.birds = parse_style_strength(argv[++i]);
        } else if (arg == "--precipitation" && i + 1 < argc) {
            out.style.precipitation = parse_style_strength(argv[++i]);
        } else if (arg == "--capital" && i + 1 < argc) {
            out.capital = argv[++i];
        } else if (arg == "--forest-range" && i + 1 < argc) {
            out.style.forest_range = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--wind" && i + 1 < argc) {
            out.style.wind_azimuth_deg = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--wind-strength" && i + 1 < argc) {
            out.style.wind = parse_style_strength(argv[++i]);
        } else if (arg == "--clouds" && i + 1 < argc) {
            out.style.clouds = parse_style_strength(argv[++i]);
        } else if (arg == "--select" && i + 1 < argc) {
            out.select_id = std::atoi(argv[++i]);
        } else if (arg == "--gallery-tips") {
            out.gallery = true;
            out.gallery_tips = true;
        } else if (arg == "--gallery") {
            out.gallery = true;
        } else if (arg == "--event-live" || arg == "--event-live-smoke") {
            out.live_event = true;
            out.live_event_smoke = arg == "--event-live-smoke";
        } else if (arg == "--event") {
            out.event = true;
        } else if (arg == "--menu") {
            out.menu = 1;
        } else if (arg == "--menu-restore-smoke") {
            out.menu_restore_smoke = true;
        } else if (arg == "--pause-save-smoke") {
            out.pause_save_smoke = true;
        } else if (arg == "--menu-first") {
            out.menu = 2;
        } else if (arg == "--menu-overview") {
            out.menu = 3;
        } else if (arg == "--menu-screen" && i + 1 < argc) {
            out.menu_screen = argv[++i];
            if (out.menu == 0) {
                out.menu = 1;
            }
        } else if (arg == "--no-hud") {
            out.no_hud = true;
        } else if (arg == "--no-labels") {
            out.no_labels = true;
        } else if (arg == "--polities" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value != "on" && value != "off") {
                std::fprintf(stderr, "--polities must be on or off\n");
                return false;
            }
            out.polities = value == "on";
        } else if (arg == "--no-ui") {
            out.no_ui = true;
        } else if (arg == "--bench") {
            out.bench = true;
            out.no_vsync = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                out.bench_frames = std::atoll(argv[++i]);
            }
        } else if (arg == "--bench-save") {
            if (out.bench_save || i + 2 >= argc || argv[i + 1][0] == '\0' || argv[i + 2][0] == '\0' ||
                argv[i + 1][0] == '-' || argv[i + 2][0] == '-') {
                std::fprintf(stderr, "--bench-save expects one INPUT and one new OUTPUT path\n");
                return false;
            }
            out.bench_save = SaveFrameBenchOptions{std::filesystem::u8path(argv[i + 1]),
                                                   std::filesystem::u8path(argv[i + 2])};
            i += 2;
        } else if (arg == "--shot" && i + 1 < argc) {
            out.shot_file = argv[++i];
        } else if (arg == "--capture" || arg == "--press") {
            out.capture = true;
        } else if (arg == "--ui" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value != "on" && value != "off") {
                std::fprintf(stderr, "--ui must be on or off\n");
                return false;
            }
            out.ui_mode = value == "on" ? 1 : 0;
        } else if (arg == "--labels" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (value != "on" && value != "off") {
                std::fprintf(stderr, "--labels must be on or off\n");
                return false;
            }
            out.labels_mode = value == "on" ? 1 : 0;
        } else if (arg == "--shot-preset" && i + 1 < argc) {
            out.shot_preset = argv[++i];
        } else if (arg == "--capture-set" && i + 1 < argc) {
            out.capture_set = argv[++i];
        } else if (arg == "--flythrough" && i + 1 < argc) {
            out.flythrough = argv[++i];
        } else if (arg == "--ui-scene" && i + 1 < argc) {
            out.ui_scene = argv[++i];
        } else if (arg == "--lang" && i + 1 < argc) {
            out.lang = argv[++i];
            if (out.lang != "ru" && out.lang != "en") {
                std::fprintf(stderr, "--lang must be ru or en\n");
                return false;
            }
        } else if (arg == "--ui-samples" && i + 1 < argc) {
            out.ui_samples = std::clamp(std::atoi(argv[++i]), 1, 16);
        } else if (arg == "--list-presets") {
            out.list_presets = true;
        } else if (arg == "--fps" && i + 1 < argc) {
            out.capture_fps = std::clamp(std::atoi(argv[++i]), 1, 240);
        } else if (arg == "--seconds" && i + 1 < argc) {
            out.capture_seconds = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--capture-dir" && i + 1 < argc) {
            out.capture_dir = std::filesystem::u8path(argv[++i]);
        } else if (arg == "--warmup" && i + 1 < argc) {
            out.warmup_frames = std::clamp(std::atoi(argv[++i]), 0, 600);
        } else if (arg == "--settle" && i + 1 < argc) {
            out.settle_frames = std::clamp(std::atoi(argv[++i]), 0, 60);
        } else if (arg == "--lock-scenery") {
            out.lock_scenery = true;
        } else if (arg == "--subframes" && i + 1 < argc) {
            out.subframes = std::clamp(std::atoi(argv[++i]), 1, 16);
        } else if (arg == "--shutter" && i + 1 < argc) {
            out.shutter = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0f, 1.0f);
        } else if (arg == "--capture-log" && i + 1 < argc) {
            out.capture_log = std::filesystem::u8path(argv[++i]);
        } else if (arg == "--tilt" && i + 1 < argc) {
            out.view_tilt_deg = static_cast<float>(std::atof(argv[++i]));
        } else if (arg == "--view" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f,%f,%f", &out.view_fx, &out.view_fy, &out.view_dist, &out.view_yaw) != 4) {
                std::fprintf(stderr, "--view expects fx,fy,distance,yaw (e.g. 0.5,0.5,800,0.3)\n");
                return false;
            }
        } else if (arg == "--scenario" && i + 1 < argc) {
            const std::string_view scenario = argv[++i];
            if (scenario == "demo") {
                out.scenario = ScenarioKind::Demo;
            } else if (scenario == "m1") {
                out.scenario = ScenarioKind::M1;
            } else if (scenario == "dynasty") {
                out.scenario = ScenarioKind::Dynasty;
            } else if (scenario == "boyar_plot") {
                out.scenario = ScenarioKind::Campaign;
            } else if (scenario == "succession") {
                out.scenario = ScenarioKind::Succession;
            } else {
                std::fprintf(stderr, "--scenario must be demo, m1, dynasty, succession or boyar_plot\n");
                return false;
            }
        } else if (arg == "--dev") {
            out.dev = true;
        } else if (arg == "--data" && i + 1 < argc) {
            out.data_root = argv[++i];
        } else if (arg == "--map" && i + 1 < argc) {
            out.map_file = argv[++i];
        } else if (arg == "--gen" && i + 1 < argc) {
            unsigned w = 0;
            unsigned h = 0;
            if (std::sscanf(argv[++i], "%ux%u", &w, &h) != 2 || w < 64 || h < 32) {
                std::fprintf(stderr, "--gen expects WIDTHxHEIGHT, e.g. 4096x2048\n");
                return false;
            }
            out.gen_width = w;
            out.gen_height = h;
            out.gen_size_set = true;
        } else if (arg == "--provinces" && i + 1 < argc) {
            out.provinces = static_cast<std::uint32_t>(std::atoi(argv[++i]));
            out.provinces_set = true;
        } else {
            std::fprintf(stderr,
                         "usage: patriarch_spike [--scenario demo|m1|dynasty|succession|boyar_plot] [--data DIR] [--map FILE | --gen WxH]\n"
                         "                       [--provinces N (demo)] [--dev (m1, boyar_plot, F6)] [--frames N] [--hidden] [--windowed]\n"
                         "                       [--bench-save INPUT OUTPUT --offscreen WxH]\n"
                         "                       [--select ID] [--borders on|off] [--painterly on|off|X] [--wind DEG] [--wind-strength on|off|X] [--clouds on|off|X] [--farmland on|off|X] [--outskirts on|off|X] [--rivers on|off|X] [--roads on|off|X] [--forest on|off|X] [--far-forest on|off|X] [--forest-range X] [--quality low|medium|high] [--shadow-level off|low|medium|high] [--settlements on|off|X] [--smoke on|off|X] [--mist on|off|X] [--birds on|off|X] [--precipitation on|off|X] [--capital KEY] [--style off|winter|auto] [--lighting default|golden] [--season auto|winter|spring|summer|autumn] [--date YYYY-MM-DD] [--no-vsync] [--no-ui] [--no-labels] [--polities on|off] [--offscreen WxH] [--no-sim] [--sim-speed N] [--ui-scale X] [--bench [FRAMES]] [--gallery]\n"
                         "                       [--menu | --menu-first | --menu-overview | --menu-screen NAME] [--event | --event-live]\n"
                         "                       [--vessels on|off|X] [--road-crossings on|off|X] [--road-traffic on|off|X]\n"
                         "                       [--capture] [--ui on|off] [--labels on|off] [--list-presets]\n"
                         "                       [--capture-dof on|off|X]\n"
                         "                       [--shot-preset NAME [--shot FILE] | --capture-set NAMES|all | --flythrough NAME|A,B,C | --ui-scene NAMES|all [--ui-samples N]]\n"
                         "                       [--fps N] [--seconds N] [--capture-dir DIR] [--warmup N] [--settle N] [--subframes N] [--shutter X] [--lock-scenery] [--capture-log FILE]\n");
            return false;
        }
    }
    // The golden hour (E5-A5): the preset of the winter concept. It is the default look while the map is winter
    // (decided per frame, see the main loop); explicit --sun, --shadows and --haze still win over its values.
    out.golden_light = out.light;
    {
        const pat::engine::MapLighting golden = pat::engine::golden_hour_lighting();
        pat::engine::MapLighting& g = out.golden_light;
        if (!out.sun_set) {
            g.sun_azimuth_deg = golden.sun_azimuth_deg;
            g.sun_elevation_deg = golden.sun_elevation_deg;
        }
        if (!out.shadows_set) {
            g.shadow_steps = golden.shadow_steps;
        }
        if (!out.haze_set) {
            g.haze = golden.haze;
        }
        g.shadow_strength = golden.shadow_strength;
        g.sun_intensity = golden.sun_intensity;
        g.sky = golden.sky;
        g.sky_gold = golden.sky_gold;
        g.custom_haze = golden.custom_haze;
        std::copy(std::begin(golden.haze_rgb), std::end(golden.haze_rgb), std::begin(g.haze_rgb));
    }
    // Capture mode (E5-A14): any capture task turns it on. The frame is the map alone (no interface unless the
    // flags ask for a window), offscreen at a fixed size, and the world stays where it is (paused).
    const int capture_tasks = static_cast<int>(!out.shot_preset.empty()) + static_cast<int>(!out.capture_set.empty()) +
                              static_cast<int>(!out.flythrough.empty()) + static_cast<int>(!out.ui_scene.empty());
    if (capture_tasks > 1) {
        std::fprintf(stderr, "choose one of --shot-preset, --capture-set, --flythrough and --ui-scene\n");
        return false;
    }
    if (capture_tasks == 1 || out.list_presets) {
        out.capture = true;
    }
    if (out.capture) {
        const bool window_asked =
            out.menu != 0 || out.event || out.gallery || out.gallery_tips || !out.ui_scene.empty();
        if (out.ui_mode == 0 || (out.ui_mode < 0 && !window_asked)) {
            out.no_ui = true;
        } else if (out.ui_mode == 1) {
            out.no_ui = false;
        }
        if (out.offscreen_w == 0 && !out.hidden) {
            out.offscreen_w = 1920;
            out.offscreen_h = 1080;
        }
        if (!out.sim_speed_set) {
            out.sim_speed = 0;
            out.sim_speed_set = true;
        }
        out.no_vsync = true;
    }
    if (out.bench_save) {
        if (out.offscreen_w == 0 || out.hidden) {
            std::fprintf(stderr, "--bench-save requires hardware rendering with --offscreen WxH\n");
            return false;
        }
        if (out.bench || out.max_frames >= 0 || out.capture || !out.shot_file.empty() || out.menu != 0 ||
            out.live_event || out.menu_restore_smoke || out.pause_save_smoke || out.dev || out.sim_speed_set ||
            out.day_seconds > 0.0f) {
            std::fprintf(stderr,
                         "--bench-save controls frame count and freezes the simulation. "
                         "Use it without --bench, --frames, captures, menus, live events, smoke modes, "
                         "--dev, --sim-speed or --day-seconds\n");
            return false;
        }
        out.no_sim = true;
        out.no_vsync = true;
    }
    if (out.scenario != ScenarioKind::Demo && out.provinces_set) {
        std::fprintf(stderr, "--provinces is only available for the demo scenario\n");
        return false;
    }
    if (out.live_event && (out.event || out.no_sim || out.no_ui || out.scenario != ScenarioKind::Demo ||
                           out.menu != 0 || out.capture || !out.map_file.empty())) {
        std::fprintf(stderr, "--event-live requires the generated demo map and active simulation/UI\n");
        return false;
    }
    if (out.menu_restore_smoke && (!out.hidden || out.menu != 1 || out.user_dir.empty() || out.no_sim ||
                                    out.no_ui || !out.menu_screen.empty() || out.capture)) {
        std::fprintf(stderr, "--menu-restore-smoke requires --hidden --menu --user-dir DIR and a running simulation\n");
        return false;
    }
    if (out.pause_save_smoke && (!out.hidden || out.menu != 0 || out.user_dir.empty() || out.no_sim ||
                                 out.no_ui || out.capture || out.live_event || out.event || out.sim_speed != 0)) {
        std::fprintf(stderr, "--pause-save-smoke requires --hidden --user-dir DIR --sim-speed 0 and a running simulation\n");
        return false;
    }
    if (out.dev && out.scenario != ScenarioKind::M1 && out.scenario != ScenarioKind::Campaign) {
        std::fprintf(stderr, "--dev requires --scenario m1 or boyar_plot\n");
        return false;
    }
    return true;
}

/// One unit of work of the capture mode (E5-A14): a still frame of a preset or a flight along a camera path.
struct CaptureTask {
    std::string name;                                   // the preset or flight; names the files
    const pat::content::CapturePreset* look = nullptr;  // date, light, map mode, selection (the first pose of a flight)
    pat::game::CameraFlight path;                       // one key for a still frame
    pat::game::FrameSchedule schedule;                  // one frame for a still frame
    bool flight = false;
    float ground_smooth_s =
        0.0f;  // seconds of the window that smooths the ground height under the target (0 = raw)
    const pat::content::CaptureUiScene* scene =
        nullptr;      // a teaser scene: the script of the windows (a flight of its own)
    int samples = 1;  // draws blended into one saved frame (temporal supersampling of a scene)
    std::filesystem::path out;  // the PNG file of a still frame, the directory of the PNG sequence of a flight
};

#ifdef PAT_SPIKE_HAS_COURT_DIALOGS
/// The gift window of a teaser scene: the amounts of the board with the favour they bring (demo numbers).
pat::ui::GiftSnapshot teaser_gift() {
    constexpr std::int64_t kTreasury = 2340;
    pat::ui::GiftSnapshot gift;
    for (const auto& [rubles, favor] : {std::pair<std::int64_t, std::int32_t>{100, 25}, {500, 90}, {1000, 150}, {1500, 200}}) {
        gift.steps.push_back({rubles, favor, kTreasury - rubles, rubles <= kTreasury});
    }
    gift.selected = 1;
    return gift;
}

pat::ui::PetitionReview teaser_petition() {
    // The example balance on the petition board is 64 points.
    return pat::game::petition_review(pat::sim::InfluenceRules::defaults(), 6400);
}
#endif

std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> out;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        const std::size_t end = std::min(text.find(',', begin), text.size());
        if (end > begin) {
            out.push_back(text.substr(begin, end - begin));
        }
        begin = end + 1;
    }
    return out;
}

/// Resolves --shot-preset, --capture-set and --flythrough against the loaded presets. Returns an empty
/// string, or the reason why the request cannot be served.
std::string build_capture_tasks(const Options& opt, const pat::content::CaptureSet& set, std::vector<CaptureTask>& tasks) {
    const auto still = [&](const pat::content::CapturePreset& preset) {
        CaptureTask task;
        task.name = preset.id;
        task.look = &preset;
        task.path = pat::game::CameraFlight({preset.pose}, false);
        task.schedule = pat::game::FrameSchedule::make(opt.capture_fps, 0.0f);
        tasks.push_back(std::move(task));
    };
    const auto unknown = [&](const std::string& name) {
        std::string known;
        for (const auto& preset : set.presets) {
            known += (known.empty() ? "" : ", ") + preset.id;
        }
        return "unknown preset '" + name + "' (known: " + known + ")";
    };
    if (!opt.shot_preset.empty()) {
        const auto* preset = set.find_preset(opt.shot_preset);
        if (preset == nullptr) {
            return unknown(opt.shot_preset);
        }
        still(*preset);
    } else if (!opt.capture_set.empty()) {
        if (opt.capture_set == "all") {
            for (const auto& preset : set.presets) {
                still(preset);
            }
        } else {
            for (const std::string& name : split_list(opt.capture_set)) {
                const auto* preset = set.find_preset(name);
                if (preset == nullptr) {
                    return unknown(name);
                }
                still(*preset);
            }
        }
    } else if (!opt.ui_scene.empty()) {
        std::vector<std::string> names;
        if (opt.ui_scene == "all") {
            for (const auto& scene : set.ui_scenes) {
                names.push_back(scene.id);
            }
        } else {
            names = split_list(opt.ui_scene);
        }
        for (const std::string& name : names) {
            const auto* scene = set.find_ui_scene(name);
            if (scene == nullptr) {
                std::string known;
                for (const auto& each : set.ui_scenes) {
                    known += (known.empty() ? "" : ", ") + each.id;
                }
                return "unknown ui scene '" + name + "' (known: " + known + ")";
            }
            const auto* from = set.find_preset(scene->preset);
            if (from == nullptr) {
                return unknown(scene->preset);
            }
            std::vector<pat::content::CapturePose> keys{from->pose};
            if (!scene->preset_to.empty()) {
                const auto* to = set.find_preset(scene->preset_to);
                if (to == nullptr) {
                    return unknown(scene->preset_to);
                }
                keys.push_back(to->pose);
            }
            CaptureTask task;
            task.name = scene->id;
            task.look = from;
            task.path = pat::game::CameraFlight(std::move(keys), false);
            task.schedule = pat::game::FrameSchedule::make(
                opt.capture_fps, opt.capture_seconds > 0.0f ? opt.capture_seconds : scene->seconds);
            task.flight = true;
            task.scene = scene;
            task.samples = opt.ui_samples;
            tasks.push_back(std::move(task));
        }
    } else if (!opt.flythrough.empty()) {
        std::vector<std::string> poses;
        float seconds = 10.0f;
        bool loop = false;
        if (const auto* flight = set.find_flythrough(opt.flythrough)) {
            poses = flight->poses;
            seconds = flight->seconds;
            loop = flight->loop;
        } else {
            poses = split_list(opt.flythrough);  // an ad hoc flight: --flythrough preset_a,preset_b,...
            if (poses.size() < 2) {
                return "unknown flythrough '" + opt.flythrough + "' (a list of at least two presets is also accepted)";
            }
        }
        std::vector<pat::content::CapturePose> keys;
        std::vector<float> days;
        for (const std::string& name : poses) {
            const auto* preset = set.find_preset(name);
            if (preset == nullptr) {
                return unknown(name);
            }
            keys.push_back(preset->pose);
            if (preset->date) {
                days.push_back(static_cast<float>(
                    pat::sim::Date::from_ymd(preset->date->year, preset->date->month, preset->date->day).days()));
            }
        }
        const auto* named = set.find_flythrough(opt.flythrough);
        CaptureTask task;
        task.name = set.find_flythrough(opt.flythrough) != nullptr ? opt.flythrough : "flight";
        task.look = set.find_preset(poses.front());
        if (named != nullptr && !named->times.empty()) {
            task.path = pat::game::CameraFlight(std::move(keys), named->times,
                                                named->blend_dates ? std::move(days) : std::vector<float>{});
        } else {
            task.path = pat::game::CameraFlight(std::move(keys), loop);
        }
        task.ground_smooth_s = named != nullptr ? named->ground_smooth : 0.0f;
        task.schedule = pat::game::FrameSchedule::make(opt.capture_fps, opt.capture_seconds > 0.0f ? opt.capture_seconds : seconds, loop);
        task.flight = true;
        tasks.push_back(std::move(task));
    }
    return {};
}

/// Path parameter in [0, 1] of the frame position `frame` (fractional for a sub-frame) of a task. Timed flights run
/// at their own pace (the ease is in the curve); the others keep the soft start and stop of the schedule.
float capture_u(const CaptureTask& task, float frame) {
    const auto& schedule = task.schedule;
    const float span = static_cast<float>(std::max(schedule.frames - 1, 1));
    const float t = std::clamp(frame / span, 0.0f, 1.0f);
    if (task.path.timed() || schedule.loop) {
        return t;
    }
    const float smooth = t * t * (3.0f - 2.0f * t);
    return t + (smooth - t) * 0.6f;
}

std::int64_t now_ns() {
    return static_cast<std::int64_t>(SDL_GetTicksNS());
}

double percentile(std::vector<double> v, double p) {
    if (v.empty()) {
        return 0.0;
    }
    std::sort(v.begin(), v.end());
    const auto idx = static_cast<std::size_t>(p * static_cast<double>(v.size() - 1) + 0.5);
    return v[idx];
}

void report_bench_process_memory([[maybe_unused]] std::string_view benchmark) {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) != 0) {
        std::printf("%.*s: process memory %.0f MiB working set, %.0f MiB peak\n",
                    static_cast<int>(benchmark.size()), benchmark.data(),
                    static_cast<double>(counters.WorkingSetSize) / (1024.0 * 1024.0),
                    static_cast<double>(counters.PeakWorkingSetSize) / (1024.0 * 1024.0));
    }
#endif
}

class SaveFrameBench {
public:
    bool prepare(const SaveFrameBenchOptions& options) {
        const auto parent = options.output.has_parent_path() ? options.output.parent_path()
                                                             : std::filesystem::path(".");
        std::error_code ec;
        if (!std::filesystem::is_directory(parent, ec)) {
            std::fprintf(stderr, "bench-save: OUTPUT needs an existing parent directory\n");
            return false;
        }

        // SaveService uses the sibling .tmp name while it writes.
        auto temporary = options.output;
        temporary += ".tmp";
        for (const auto& path : {options.output, temporary}) {
            const auto state = std::filesystem::symlink_status(path, ec);
            if (std::filesystem::exists(state) || (ec && ec != std::errc::no_such_file_or_directory)) {
                std::fprintf(stderr, "bench-save: OUTPUT and its .tmp sibling must be unused\n");
                return false;
            }
        }

        const auto bytes = pat::sim::read_file(options.input);
        if (!bytes) {
            std::fprintf(stderr, "bench-save: cannot read INPUT: %s\n", bytes.error().message.c_str());
            return false;
        }
        auto loaded = pat::sim::deserialize_save(bytes.value());
        if (!loaded) {
            std::fprintf(stderr, "bench-save: cannot decode INPUT: %s\n", loaded.error().message.c_str());
            return false;
        }

        auto save = std::move(loaded).value();
        source_world_.emplace(std::move(save.world));
        snapshot_ = source_world_->snapshot();
        pending_internal_ = std::move(save.pending_internal);
        request_.path = options.output;
        request_.summary = std::move(save.summary);
        request_.summary.kind = pat::sim::SaveKind::Manual;
        request_.create_only = true;
        baseline_ms_.reserve(kBaselineFrames);
        saving_ms_.reserve(1024);
        return true;
    }

    bool begin_frame(std::int64_t frame_start) {
        if (baseline_ms_.size() < kBaselineFrames) {
            return true;
        }
        if (save_start_ns_ == 0) {
            save_start_ns_ = frame_start;
            if (service_.request(std::move(request_)) != pat::game::RequestOutcome::Queued ||
                !service_.capture(snapshot_, pending_internal_)) {
                const auto status = service_.status();
                std::fprintf(stderr, "bench-save: could not submit save: %s\n", status.message.c_str());
                return false;
            }
            return true;
        }

        // At this boundary the previous frame is already recorded. Avoid measuring a new frame
        // once the service's atomic publication has completed.
        if (service_.busy()) {
            return true;
        }
        save_finish_ns_ = now_ns();
        return false;
    }

    void record_frame(std::int64_t frame_start) {
        if (warmup_frames_ < kWarmupFrames) {
            ++warmup_frames_;
            return;
        }
        const double ms = static_cast<double>(now_ns() - frame_start) * 1e-6;
        auto& samples = save_start_ns_ == 0 ? baseline_ms_ : saving_ms_;
        samples.push_back(ms);
    }

    bool report(std::string_view adapter) const {
        std::printf("bench-save: backend d3d11-offscreen adapter '%.*s' warmup_frames %zu\n",
                    static_cast<int>(adapter.size()), adapter.data(), warmup_frames_);
        if (save_finish_ns_ == 0 || saving_ms_.empty()) {
            std::fprintf(stderr, "bench-save: run ended before a complete save was observed\n");
            return false;
        }
        const auto status = service_.status();
        const bool succeeded = status.state == pat::game::SaveState::Done && status.bytes_written > 0;
        std::printf("bench-save: baseline frame_ms n %zu p99 %.3f max %.3f\n", baseline_ms_.size(),
                    percentile(baseline_ms_, 0.99), *std::max_element(baseline_ms_.begin(), baseline_ms_.end()));
        std::printf("bench-save: saving frame_ms n %zu p99 %.3f max %.3f\n", saving_ms_.size(),
                    percentile(saving_ms_, 0.99), *std::max_element(saving_ms_.begin(), saving_ms_.end()));
        std::printf("bench-save: save status %s elapsed_ms %.3f bytes %llu\n", succeeded ? "done" : "failed",
                    static_cast<double>(save_finish_ns_ - save_start_ns_) * 1e-6,
                    static_cast<unsigned long long>(status.bytes_written));
        report_bench_process_memory("bench-save");
        if (!succeeded) {
            std::fprintf(stderr, "bench-save: %s\n", status.message.c_str());
        }
        return succeeded;
    }

private:
    static constexpr std::size_t kWarmupFrames = 60;
    static constexpr std::size_t kBaselineFrames = 300;

    pat::game::SaveService service_;
    pat::game::SaveRequest request_;
    std::optional<pat::sim::World> source_world_;
    std::shared_ptr<const pat::sim::World> snapshot_;
    std::vector<pat::sim::Command> pending_internal_;
    std::vector<double> baseline_ms_;
    std::vector<double> saving_ms_;
    std::size_t warmup_frames_ = 0;
    std::int64_t save_start_ns_ = 0;
    std::int64_t save_finish_ns_ = 0;
};

const char* mode_name(pat::engine::MapMode m) {
    switch (m) {
        case pat::engine::MapMode::Terrain: return "terrain";
        case pat::engine::MapMode::Owners: return "owners";
        case pat::engine::MapMode::Mood: return "mood";
        case pat::engine::MapMode::Random: return "random";
        default: return "?";
    }
}

/// Opens the start menu at the screen `name` (--menu-screen; the screenshots of the boards): main, load,
/// overview, new (choice of the house), custom (own house), goal, goal-custom, world (preparation at 68 %),
/// restore, ready (world ready), saved (save ready); settings (tab "Изображение"), settings-interface,
/// settings-audio, settings-controls (the tabs), settings-changed ("есть изменения"), settings-saved
/// ("изменения сохранены"), settings-save (the dialog "Сохранить изменения?"), settings-reset (the dialog
/// "Вернуть настройки по умолчанию?"), settings-rebind (the dialog "Нажмите новую клавишу"). An empty or
/// unknown name opens the main menu.
void open_menu_screen(pat::ui::MenuWindow& menu, const std::string& name) {
    using pat::ui::MenuScreen;
    using pat::ui::MenuWorldKind;
    using pat::ui::SettingsTab;
    if (name.rfind("settings", 0) == 0) {
        menu.open(MenuScreen::Settings);
        if (name == "settings-interface" || name == "settings-changed" || name == "settings-saved" ||
            name == "settings-save") {
            menu.press_tab(SettingsTab::Interface);
        } else if (name == "settings-audio") {
            menu.press_tab(SettingsTab::Audio);
        } else if (name == "settings-controls" || name == "settings-rebind") {
            menu.press_tab(SettingsTab::Controls);
        }
        if (name == "settings-changed" || name == "settings-saved" || name == "settings-save") {
            menu.press_setting(5);  // "Уменьшение анимации" goes on
        }
        if (name == "settings-saved") {
            menu.press_apply();
        } else if (name == "settings-save") {
            menu.press_back();
        } else if (name == "settings-reset") {
            menu.press_defaults();
        } else if (name == "settings-rebind") {
            menu.press_setting(0);
        }
    } else if (name == "load") {
        menu.open(MenuScreen::Load);
    } else if (name == "overview") {
        menu.open(MenuScreen::Overview);
    } else if (name == "new") {
        menu.open(MenuScreen::NewGame);
    } else if (name == "custom") {
        menu.open(MenuScreen::Custom);
    } else if (name == "goal" || name == "goal-custom") {
        menu.set_custom_flow(name == "goal-custom");
        menu.open(MenuScreen::Goal);
    } else if (name == "world") {
        menu.open_world(MenuWorldKind::NewGame, 68);
    } else if (name == "restore") {
        menu.open_world(MenuWorldKind::Restore, 68);
    } else if (name == "ready") {
        menu.open_world(MenuWorldKind::NewGame, 100);
    } else if (name == "saved") {
        menu.open_world(MenuWorldKind::Restore, 100);
    } else {
        if (!name.empty() && name != "main") {
            PAT_LOG_WARN("spike", "menu: unknown screen '{}'", name);
        }
        menu.open(MenuScreen::Main);
    }
}

std::string restore_error(const pat::loc::Localizer& loc, pat::game::LoadReason reason) {
    using pat::game::LoadReason;
    switch (reason) {
        case LoadReason::NewerFormat:
            return loc.format("ui.menu.load.newer");
        case LoadReason::DifferentCrisisRules:
            return loc.format("ui.menu.load.crisis_rules");
        case LoadReason::DifferentArmyRules:
            return loc.format("ui.menu.load.army_rules");
        case LoadReason::DifferentContent:
            return loc.format("ui.menu.load.foreign");
        case LoadReason::Damaged:
            return loc.format("ui.menu.load.corrupt");
        case LoadReason::UnreadableDisk:
            return loc.format("ui.menu.load.unreadable");
        case LoadReason::NoMigration:
            return loc.format("ui.menu.load.no_migration");
        default:
            return loc.format("ui.menu.load.failed");
    }
}

}  // namespace

int main(int argc, char** argv) {
    using namespace pat::engine;
    namespace mapdata = pat::mapdata;

#ifdef PATRIARCH_PORTABLE
    // Resolve every bundled resource from the executable, including launches from a shortcut.
    const char* base = SDL_GetBasePath();
    if (base == nullptr) {
        std::fprintf(stderr, "cannot locate the application directory\n");
        return 1;
    }
    std::error_code path_error;
    std::filesystem::current_path(std::filesystem::u8path(base), path_error);
    if (path_error) {
        std::fprintf(stderr, "cannot open the application directory: %s\n", path_error.message().c_str());
        return 1;
    }
    constexpr const char* kProfile = "PatriarchAlpha";
#else
    constexpr const char* kProfile = "Patriarch";
#endif

    Options opt;
    if (!parse_options(argc, argv, opt)) {
        return 2;
    }

#ifdef PATRIARCH_PORTABLE
    if (argc == 1) {
        opt.scenario = ScenarioKind::Succession;
    }
#endif
    const bool succession = opt.scenario == ScenarioKind::Succession;
    const bool campaign = opt.scenario == ScenarioKind::Campaign;
    // The full campaign owns its event set. Only the original M1 demo reloads definitions.
    const bool reload_m1 = opt.dev && opt.scenario == ScenarioKind::M1;
    const bool family_play = succession || campaign;
    const bool family_default_view = family_play && opt.view_dist <= 0.0f;
    if (family_play) {
        if (opt.gen_size_set || opt.no_sim || opt.event || opt.no_ui) {
            std::fprintf(stderr, "a playable family scenario requires the PMD2 map, simulation and interface\n");
            return 2;
        }
        if (opt.map_file.empty()) {
            opt.map_file = "map/physical.pmd";
        }
        opt.menu = 1;
        opt.sim_speed = 0;
        opt.start_mode = static_cast<int>(MapMode::Terrain);
        if (family_default_view) {
            // Opening backdrop. On entering the game the camera goes to the player's holding.
            opt.view_fx = 0.1732f;
            opt.view_fy = 0.5508f;
            opt.view_dist = 110.0f;
            opt.view_yaw = 0.35f;
        }
    }

    std::optional<SaveFrameBench> save_frame_bench;
    if (opt.bench_save) {
        save_frame_bench.emplace();
        if (!save_frame_bench->prepare(*opt.bench_save)) {
            return 1;
        }
    }

    pat::spike::LaunchDesc launch_desc;
    launch_desc.enabled = pat::spike::has_launch_sequence({
        opt.hidden, opt.offscreen_w > 0, opt.capture, !opt.shot_file.empty(),
        opt.bench || opt.bench_save.has_value(), opt.max_frames >= 0, opt.no_ui});
    launch_desc.fullscreen = !opt.windowed;
    launch_desc.art_directory = PATRIARCH_SPIKE_ART_DIR;
    launch_desc.font_directory = PATRIARCH_SPIKE_FONT_DIR;
    launch_desc.data_directory = opt.data_root;
    launch_desc.language = opt.lang.empty() ? "ru" : opt.lang;
    pat::spike::LaunchSequence launch(std::move(launch_desc));

    // ---- settings (E13-T09): read before the window opens; a headless run reads nothing unless --user-dir is given
    std::filesystem::path settings_path;
    pat::ui::SettingsFile settings_file;
    if (opt.user_dir.empty() && !opt.hidden) {
        if (char* pref = SDL_GetPrefPath("Patriarch", kProfile)) {
            opt.user_dir = std::filesystem::u8path(pref);
            SDL_free(pref);
        }
    }
#ifndef PATRIARCH_PORTABLE
    if (succession && !opt.user_dir.empty()) {
        opt.user_dir /= "Succession";
    }
#endif
    if (campaign && !opt.user_dir.empty()) {
        opt.user_dir /= "M1";
    }
    if (!opt.user_dir.empty()) {
        settings_path = opt.user_dir / "settings.pd";
        settings_file = pat::ui::load_settings(settings_path).file;
        if (!opt.ui_scale_given) {
            opt.user_ui_scale = pat::ui::user_ui_scale_of(settings_file.model);
        }
    }

    // ---- quality of the map style (E5-A13): the flag, else the saved setting; offscreen runs (captures, measurements)
    // do not depend on the player's file and use medium.
    int map_quality_index = opt.quality >= 0 ? opt.quality : opt.offscreen_w > 0 ? 1 : settings_file.model.map_quality;
    int shadow_level = opt.shadow_level >= 0 ? opt.shadow_level : opt.offscreen_w > 0 ? 2 : settings_file.model.shadows;

    // ---- capture mode (E5-A14): presets and the list of work, checked before the (slow) map is loaded
    pat::content::CaptureSet capture_presets;
    std::vector<CaptureTask> capture_tasks;
    if (opt.capture) {
        const pat::data::DirectorySource capture_source(opt.data_root / "capture");
        auto loaded_presets = pat::content::load_capture_content(capture_source);
        if (!loaded_presets) {
            PAT_LOG_ERROR("spike", "capture presets: {}", pat::content::format_errors(loaded_presets.error()));
            return 1;
        }
        capture_presets = std::move(loaded_presets).value();
        if (opt.list_presets) {
            for (const auto& preset : capture_presets.presets) {
                std::printf("preset      %-22s %s\n", preset.id.c_str(), preset.title.c_str());
            }
            for (const auto& scene : capture_presets.ui_scenes) {
                std::printf("ui scene    %-22s %s (%zu cues, %.0f s)\n", scene.id.c_str(), scene.title.c_str(),
                            scene.script.cues().size(), static_cast<double>(scene.seconds));
            }
            for (const auto& flight : capture_presets.flythroughs) {
                std::printf("flythrough  %-22s %s (%zu poses, %.0f s)\n", flight.id.c_str(), flight.title.c_str(),
                            flight.poses.size(), static_cast<double>(flight.seconds));
            }
            return 0;
        }
        const std::string problem = build_capture_tasks(opt, capture_presets, capture_tasks);
        if (!problem.empty()) {
            std::fprintf(stderr, "%s\n", problem.c_str());
            return 2;
        }
    }
    const bool capturing = !capture_tasks.empty();

    // ---- map data
    mapdata::MapData map;
    std::optional<pat::sim::World> family_world;
    if (succession) {
        family_world.emplace(pat::content::make_succession_v3_scenario(kSimulationSeed));
    } else if (opt.scenario == ScenarioKind::Dynasty) {
        family_world.emplace(pat::content::make_dynasty_scenario(kSimulationSeed));
    }
    if (!opt.map_file.empty()) {
        // PMD1, or either file of a PMD2 set (physical.pmd + provinces.pmd side by side, Geo-17).
        mapdata::ProvinceReadOptions read_options;
        read_options.threads = 0;  // tile decoding on all cores; the result does not depend on it
        const auto load_start = std::chrono::steady_clock::now();
        auto loaded = mapdata::load_map(opt.map_file, read_options);
        if (!loaded) {
            PAT_LOG_ERROR("spike", "cannot load map: {}", loaded.error().message);
            return 1;
        }
        map = std::move(loaded).value();
        PAT_LOG_INFO("spike",
                     "map {} loaded in {:.0f} ms: {} x {}, {} provinces",
                     opt.map_file,
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - load_start).count(),
                     map.width,
                     map.height,
                     map.province_list.size());
    } else if (opt.scenario == ScenarioKind::M1) {
        mapdata::GenParams gp = pat::content::m1_map_params();
        if (opt.gen_size_set) {
            gp.width = opt.gen_width;
            gp.height = opt.gen_height;
        }
        map = mapdata::generate_map(gp);
    } else {
        mapdata::GenParams gp;
        gp.width = opt.hidden ? std::min<std::uint32_t>(opt.gen_width, 1024) : opt.gen_width;
        gp.height = opt.hidden ? std::min<std::uint32_t>(opt.gen_height, 512) : opt.gen_height;
        gp.province_count = family_world ? static_cast<std::uint32_t>(family_world->provinces().size())
                                         : opt.hidden ? std::min<std::uint32_t>(opt.provinces, 120) : opt.provinces;
        map = mapdata::generate_map(gp);
    }

    if (launch.cancelled()) {
        return 0;
    }

    // Province keys of a PMD2 map (empty for PMD1 and generated maps): the M1 scenario binds its
    // provinces by them (#824), the polity layer below colours by them.
    std::vector<std::string> map_keys;
    if (!opt.map_file.empty()) {
        if (auto keys = mapdata::load_map_province_keys(opt.map_file); keys) {
            map_keys = std::move(keys).value();
        } else {
            PAT_LOG_WARN("spike", "map province keys: {}", keys.error().message);
        }
    }

    // Polities of 1703 (E5-A15): on a zoned real map (mapgen --import --zones) Russia is the game and the
    // neighbours are a background without interaction. Maps without zones keep every province interactive.
    pat::content::PolityLayer polities;
    if (!opt.map_file.empty() && opt.polities && !map_keys.empty()) {
        const pat::data::DirectorySource history_source(opt.data_root / "history");
        auto atlas = pat::content::load_history_content(history_source);
        auto recipe = pat::content::read_zone_recipe(opt.data_root / "history" / "1703" / "zones.json");
        if (!atlas || !recipe) {
            PAT_LOG_WARN("spike", "polities: not available ({})",
                         !atlas ? pat::content::format_errors(atlas.error()) : recipe.error().message);
        } else if (auto layer = pat::content::build_polity_layer(atlas.value(), recipe.value(), map_keys);
                   !layer) {
            PAT_LOG_WARN("spike", "polities: {}", layer.error().message);
        } else {
            polities = std::move(layer).value();
            PAT_LOG_INFO("spike", "polities: {} provinces in {} polities", polities.matched_provinces,
                         polities.polities.size());
        }
    }
    std::vector<pat::sim::ProvinceId> holdings;
    std::optional<pat::content::PreparedCampaign> preview;
    if (campaign) {
        if (map_keys.empty()) {
            PAT_LOG_ERROR("spike", "boyar_plot requires PMD2 province keys");
            return 1;
        }
        auto prepared = pat::content::prepare_campaign(
            opt.data_root, kSimulationSeed, std::nullopt, nullptr, {}, {&map, map_keys});
        if (!prepared) {
            PAT_LOG_ERROR("spike", "cannot prepare campaign: {}", prepared.error().message);
            return 1;
        }
        preview.emplace(std::move(prepared).value());
        holdings = std::move(preview->map_to_world);
    } else if (succession) {
        auto bound = pat::content::bind_succession_provinces(map, map_keys);
        if (!bound) {
            for (const auto& error : bound.error()) {
                PAT_LOG_ERROR("spike", "succession: {}", error.format());
            }
            return 1;
        }
        holdings = std::move(bound).value();
    }
    // A geographic backdrop is not a playable holding.
    const auto interactive = [&](std::uint16_t id) -> std::uint16_t {
        if (family_play && (id >= holdings.size() || !holdings[id].valid())) {
            return 0;
        }
        return polities.interactive(id) ? id : 0;
    };

    std::optional<pat::content::M1Scenario> m1;
    if (opt.scenario == ScenarioKind::M1) {
        auto loaded = pat::content::load_m1_scenario(opt.data_root, map, kSimulationSeed, map_keys);
        if (!loaded) {
            PAT_LOG_ERROR("spike", "cannot load M1 scenario: {}", loaded.error().message);
            return 1;
        }
        m1.emplace(std::move(loaded).value());
    }
    const auto* campaign_definition = preview ? preview->definition.get() : nullptr;
    const auto* named_registry = campaign_definition ? campaign_definition->registry.get() : m1 ? &m1->registry : nullptr;
    const auto map_to_world =
        std::span<const pat::sim::ProvinceId>(m1 ? m1->map_to_world : holdings);
    pat::content::M1HotReload::Snapshot presentation;
    // The English teaser spells the places in Latin letters (capture-only; the game reads names from the tables).
    std::vector<std::string> latin_province_names;
    if (m1 && opt.lang == "en") {
        for (const std::string& name : m1->province_names) {
            latin_province_names.push_back(name == "Москва" ? std::string("Moscow") : pat::spike::teaser_latin(name));
        }
    }
    const auto m1_province_names = [&]() -> std::span<const std::string> {
        if (!latin_province_names.empty()) {
            return latin_province_names;
        }
        if (preview) {
            return preview->province_names;
        }
        return presentation ? presentation->province_names : m1->province_names;
    };
    const auto province_label = [&](pat::sim::ProvinceId province) -> std::string {
        if (!named_registry || !province.valid()) {
            return {};
        }
        const auto names = m1_province_names();
        for (std::size_t raster = 1; raster < map_to_world.size() && raster < names.size(); ++raster) {
            if (map_to_world[raster] == province) {
                return names[raster];
            }
        }
        return {};
    };

    if (opt.bench && !opt.sim_speed_set) {
        opt.sim_speed = 5;  // benchmark the UI while the simulation runs at speed 5 (US-3.5)
    }

    if (launch.cancelled()) {
        return 0;
    }
    launch.set_stage(pat::spike::LaunchStage::Renderer);

    // ---- window, renderer, map view
    WindowDesc desc;
    desc.title = campaign ? "PATRIARCH | M1" : succession ? "PATRIARCH | Closed Alpha" : "Patriarch - spike";
    const bool offscreen = opt.offscreen_w > 0;
    desc.hidden = opt.hidden || offscreen;
    desc.fullscreen = !opt.windowed && !desc.hidden && !capturing && opt.shot_file.empty() && !opt.bench;
    WindowDesc initial_desc = desc;
    initial_desc.hidden = desc.hidden || launch.enabled();
    auto created = Window::create(initial_desc);
    if (!created) {
        PAT_LOG_ERROR("spike", "{}", created.error().message);
        return 1;
    }
    Window window = std::move(created).value();

    RendererDesc rdesc;
    rdesc.native_window = (opt.hidden || offscreen) ? nullptr : window.native_handle();
    rdesc.size = offscreen ? PixelSize{opt.offscreen_w, opt.offscreen_h} : window.pixel_size();
    rdesc.vsync = !opt.no_vsync;
    rdesc.software = opt.hidden;
    rdesc.shader_dir = PATRIARCH_SPIKE_SHADER_DIR;
#ifndef NDEBUG
    rdesc.debug_layer = true;
#endif
    auto renderer_result = create_renderer(rdesc);
    if (!renderer_result) {
        PAT_LOG_ERROR("spike", "renderer: {}", renderer_result.error().message);
        return 1;
    }
    std::unique_ptr<IRenderer> renderer = std::move(renderer_result).value();
    if (save_frame_bench &&
        (renderer->adapter_name().empty() || renderer->adapter_name() == "Microsoft Basic Render Driver")) {
        std::fprintf(stderr, "bench-save: no hardware D3D11 adapter is available\n");
        return 1;
    }

    if (capturing) {
        // The files of the work: name_WxH.png for a still frame (or --shot FILE), a folder name_WxH_Nfps for a flight.
        const PixelSize target = renderer->size();
        const std::string size_tag = std::to_string(target.w) + "x" + std::to_string(target.h);
        std::error_code ec;
        for (CaptureTask& task : capture_tasks) {
            if (task.flight) {
                task.out = opt.capture_dir / (task.name + "_" + size_tag + "_" + std::to_string(opt.capture_fps) + "fps");
            } else if (!opt.shot_file.empty() && capture_tasks.size() == 1) {
                task.out = opt.shot_file;
            } else {
                task.out = opt.capture_dir / (task.name + "_" + size_tag + ".png");
            }
            const std::filesystem::path folder = task.flight ? task.out : task.out.parent_path();
            if (!folder.empty()) {
                std::filesystem::create_directories(folder, ec);
            }
        }
    }

    const float gpu_mb_before = renderer->gpu_memory_mb();
    const auto t_view = std::chrono::steady_clock::now();
    // Rivers (E5-A10): the RVEC of the map file; maps without one (procedural, PMD1, older imports) get rivers
    // traced from their heights.
    std::vector<mapdata::River> rivers;
    {
        const auto t_rivers = std::chrono::steady_clock::now();
        if (!opt.map_file.empty()) {
            auto read = mapdata::read_map_rivers(opt.map_file);
            if (read) {
                rivers = std::move(read).value();
            } else {
                PAT_LOG_WARN("spike", "rivers of the map file not read: {}", read.error().message);
            }
        }
        const bool traced = rivers.empty();
        if (traced) {
            rivers = mapdata::trace_rivers(map);
        }
        PAT_LOG_INFO("spike",
                     "rivers: {} ({}) in {:.0f} ms",
                     rivers.size(),
                     traced ? "traced from the heights" : "map file",
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_rivers).count());
    }
    // Forest (E5-A8): the vegetation layer of the map file; maps without one (procedural, PMD1, older imports)
    // get procedural densities from their materials and heights.
    if (map.vegetation.empty()) {
        const auto t_vegetation = std::chrono::steady_clock::now();
        map.vegetation = mapdata::generate_vegetation(map);
        PAT_LOG_INFO(
            "spike",
            "vegetation: generated in {:.0f} ms (the map has no vegetation layer)",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_vegetation).count());
    }
    // Settlements (E5-A11): the seats of 1703 projected onto a georeferenced map, a settlement per province
    // on a generated one.
    std::vector<mapdata::SettlementSite> settlements;
    std::vector<mapdata::CityLandmark> landmarks;
    bool map_georeferenced = false;
    {
        const auto t_towns = std::chrono::steady_clock::now();
        const auto& keys = map_keys;
        std::vector<pat::content::SeatPoint> seats;
        std::optional<mapdata::GeoProjection> projection;
        if (!opt.map_file.empty()) {
            if (auto g = mapdata::load_map_georef(opt.map_file)) {
                if (auto created_projection = mapdata::GeoProjection::create(g.value())) {
                    projection.emplace(created_projection.value());
                    map_georeferenced = true;
                }
            }
            if (!keys.empty()) {
                auto read = pat::content::read_seat_points(opt.data_root / "history" / "1703" / "seats.geojson");
                if (read) {
                    seats = std::move(read).value();
                } else {
                    PAT_LOG_WARN("spike", "settlements: {}", read.error().message);
                }
            }
        }
        pat::content::SettlementInputs inputs;
        inputs.keys = keys;
        inputs.seats = seats;
        inputs.projection = projection ? &*projection : nullptr;
        // The history data has no capital yet: Moscow in 1703; on a generated map the M1 example capital.
        inputs.capital = !opt.capital.empty() ? std::string_view(opt.capital)
                         : keys.empty()        ? std::string_view("p0001")
                                               : std::string_view("ru-moskva");
        settlements = pat::content::build_settlement_sites(map, inputs);
        if (!seats.empty()) {
            const pat::data::DirectorySource source(opt.data_root);
            if (auto loaded = pat::content::load_city_landmarks(source)) {
                landmarks =
                    pat::content::bind_city_landmarks(std::move(loaded).value(), map, inputs, settlements);
            } else {
                PAT_LOG_WARN(
                    "spike", "city landmarks disabled: {}", pat::content::format_errors(loaded.error()));
            }
        }
        PAT_LOG_INFO("spike",
                     "settlements: {} ({} seats{}) in {:.0f} ms",
                     settlements.size(),
                     seats.size(),
                     projection ? ", projected" : "",
                     std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_towns).count());
        for (const pat::mapdata::SettlementSite& s : settlements) {
            if (s.rank == pat::mapdata::SettlementRank::Capital) {  // for --view: the capital as a map fraction
                PAT_LOG_INFO("spike",
                             "settlements: capital at {:.4f},{:.4f}",
                             s.x / static_cast<float>(map.width),
                             s.y / static_cast<float>(map.height));
            }
        }
    }
    // E36-T03: derived once at load, using the same settlement anchors as the visible towns.
    mapdata::RoadNetwork roads;
    if (opt.style.roads > 0.0f) {
        std::optional<pat::content::ProvinceGraphContent> graph;
        if (named_registry) {
            auto built = pat::content::build_province_graph(*named_registry, pat::content::kM1GraphId);
            if (built) {
                graph.emplace(std::move(built).value());
            } else {
                PAT_LOG_WARN("spike", "roads: province graph unavailable, drawing local trails only");
            }
        } else {
            const pat::data::DirectorySource source(opt.data_root);
            auto loaded = pat::content::load_province_graph_content(source, pat::content::kM1GraphId);
            if (loaded) {
                graph.emplace(std::move(loaded).value());
            } else {
                PAT_LOG_WARN("spike", "roads: province graph unavailable, drawing local trails only");
            }
        }
        std::vector<std::uint8_t> ranks;
        bool ranks_ok = true;
        if (!opt.map_file.empty() && !map_keys.empty()) {
            mapdata::Pmd2OpenOptions open;
            open.inspect = true;
            auto container = mapdata::Pmd2Reader::open_file(opt.map_file, open);
            if (container && container.value().header().kind == mapdata::Pmd2Kind::provinces) {
                container = mapdata::Pmd2Reader::open_file(
                    std::filesystem::path(opt.map_file).parent_path() / mapdata::kPhysicalFileName, open);
            }
            const auto rivr = mapdata::pmd2_chunk_id('R', 'I', 'V', 'R');
            if (!container) {
                PAT_LOG_WARN("spike", "roads disabled: {}", container.error().message);
                ranks_ok = false;
            } else if (container.value().find(rivr)) {
                auto raster = container.value().read_raster_u8(rivr);
                if (!raster) {
                    PAT_LOG_WARN("spike", "roads disabled: {}", raster.error().message);
                    ranks_ok = false;
                } else {
                    ranks = std::move(raster).value();
                }
            }
        }
        if (ranks_ok) {
            auto built = pat::content::build_render_roads(
                map, map_keys, settlements, graph ? &*graph : nullptr, {}, ranks);
            if (!built) {
                PAT_LOG_WARN("spike", "roads disabled: {}", built.error().message);
            } else {
                roads = std::move(built).value();
            }
        }
        PAT_LOG_INFO("spike", "roads: {} routed, {} unrouted", roads.roads.size(), roads.unrouted.size());
    }
    const bool interactive_camera = !capturing && !opt.bench && !opt.bench_save && !desc.hidden &&
                                    opt.shot_file.empty() && opt.ui_scene.empty();
    const bool complete_geo_map = !opt.map_file.empty() && map_georeferenced && polities.active() &&
                                  !map.province_list.empty() &&
                                  std::all_of(map.province_list.begin(), map.province_list.end(),
                                              [&](const mapdata::Province& province) {
                                                  return province.id > 0 && province.id <= map_keys.size() &&
                                                         !map_keys[province.id - 1].empty();
                                              });
    MapViewDesc view_desc;
    if (interactive_camera && complete_geo_map) {
        view_desc.desk_texture = std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR).parent_path() /
                                 "art" / "cartographer_oak.jpg";
    }
    view_desc.lock_scenery = opt.capture && opt.lock_scenery;
    view_desc.rivers = rivers;
    view_desc.roads = roads.roads;
    view_desc.settlements = settlements;
    view_desc.landmarks = landmarks;
    auto view_result = renderer->create_map_view(map, view_desc);
    if (!view_result) {
        PAT_LOG_ERROR("spike", "map view: {}", view_result.error().message);
        return 1;
    }
    std::unique_ptr<IMapView> view = std::move(view_result).value();
    PAT_LOG_INFO("spike", "map view ready in {:.0f} ms ({}x{} texels, {} provinces)",
                 std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_view).count(),
                 map.width, map.height, map.province_list.size());

    if (polities.active()) {
        view->set_backdrop(pat::content::backdrop_colors(polities));
    }
    const TerrainGeometry geometry = view->geometry();
    const HeightfieldPicker picker(map, geometry);

    CameraLimits limits;
    limits.map_width = geometry.width;
    limits.map_height = geometry.height;
    limits.min_distance = 18.0f;
    limits.near_style_distance = 60.0f;
    limits.max_distance = std::max(geometry.width, geometry.height) * 1.1f;
    if (interactive_camera) {
        // All polity extents remain authoritative for the far zoom, independent of physical panning.
        CameraBounds bounds{geometry.width, geometry.height, 0.0f, 0.0f};
        if (polities.active()) {
            for (const mapdata::Province& province : map.province_list) {
                if (polities.polity_of(province.id) != nullptr && province.area_px > 0) {
                    bounds.min_x = std::min(bounds.min_x, static_cast<float>(province.min_x));
                    bounds.min_y = std::min(bounds.min_y, static_cast<float>(province.min_y));
                    bounds.max_x = std::max(bounds.max_x, static_cast<float>(province.max_x) + 1.0f);
                    bounds.max_y = std::max(bounds.max_y, static_cast<float>(province.max_y) + 1.0f);
                }
            }
        }
        limits.limit_gameplay_zoom(bounds);
        if (complete_geo_map && bounds.valid()) {
            // Full real geography includes neutral shores, sea and remote islands. Captures,
            // incomplete real maps and generated maps retain their original navigation behavior.
            limits.geographic_bounds = {0.0f, 0.0f, geometry.width, geometry.height};
        }
    }
    OrbitCamera camera(limits);
    camera.set_viewport_aspect(static_cast<float>(std::max(rdesc.size.w, 1)) /
                               static_cast<float>(std::max(rdesc.size.h, 1)));
    camera.set_focus(geometry.width * 0.5f, geometry.height * 0.5f);
    camera.set_distance(geometry.width * 0.62f);  // clamped to the gameplay extent during play
    view->set_mode(static_cast<MapMode>(opt.start_mode));
    if (opt.view_dist > 0.0f) {
        camera.set_focus(geometry.width * opt.view_fx, geometry.height * opt.view_fy);
        camera.set_distance(opt.view_dist);
        camera.set_yaw(opt.view_yaw);
    }
    if (opt.view_tilt_deg != 0.0f) {
        camera.rotate(0.0f, opt.view_tilt_deg * (3.14159265f / 180.0f));
    }

    if (launch.cancelled()) {
        return 0;
    }
    launch.set_stage(pat::spike::LaunchStage::Interface);

    // ---- loop state
    FrameClock clock;
    std::vector<Event> events;
    bool running = true;
    float menu_prepare = -1.0f;  // mock progress only for the new-game preview (E30-T10)
    std::uint64_t logic_steps = 0;
    // The layout of the HUD is drawn for 1080p: the UI scale follows the window height (design_ui_scale).
    float ui_scale = design_ui_scale(renderer->size(), opt.user_ui_scale);
    std::int64_t last_title_frame_count = 0;
    std::int64_t last_frame_ns = now_ns();

    // String tables of the windows (data/loc/<language>/ui.pd). Declared before `ui`, so it outlives the
    // windows that read it; a reload in --dev mode replaces the object in place.
    pat::data::DirectorySource ui_loc_source(opt.data_root);
    const pat::data::DirectorySource event_demo_source(PATRIARCH_SPIKE_EVENT_DEMO_DIR);
    const pat::data::ContentSource* event_demo_roots[] = {&ui_loc_source, &event_demo_source};
    // English (teaser scenes): the table of the screens the teaser shows, a root of its own next to the base game.
    const pat::data::DirectorySource teaser_data_source(PATRIARCH_SPIKE_TEASER_DATA_DIR);
    const pat::data::ContentSource* teaser_roots[] = {&ui_loc_source, &teaser_data_source};
    pat::loc::LocLoadResult ui_loc_load = opt.live_event ? pat::loc::load_localization(event_demo_roots)
                                          : (opt.lang == "en" || !opt.ui_scene.empty())
                                              ? pat::loc::load_localization(teaser_roots)
                                                             : pat::loc::load_localization(ui_loc_source);
    if (opt.live_event && !ui_loc_load.ok()) {
        for (const pat::loc::LocError& error : ui_loc_load.errors) {
            PAT_LOG_ERROR("spike", "event demo localisation: {}", error.format());
        }
        return 1;
    }
    for (const pat::loc::LocError& e : ui_loc_load.errors) {
        PAT_LOG_WARN("spike", "localisation: {}", e.format());
    }
    pat::loc::Localizer& ui_loc = ui_loc_load.localizer;
    if (opt.lang == "en") {
        // No fallback to Russian: a missing English text shows as [[key]] and is listed at the end of the run.
        const std::string_view only_english[] = {"en"};
        ui_loc.set_chain(only_english);
    }

    // ---- UI overlay (RmlUi) and map labels use the game fonts from assets/fonts (PT Serif, PT Sans Caption; OFL-1.1).
    const std::filesystem::path font_dir = PATRIARCH_SPIKE_FONT_DIR;
    // ---- map labels: PT Serif, with a fitted line for each historical realm.
    std::unique_ptr<MapLabelRenderer> labels;
    bool labels_on = true;
    LabelLayoutStats label_stats;
    std::size_t label_min = ~static_cast<std::size_t>(0);
    std::size_t label_max = 0;
    // Generated test maps retain the earlier winter ink/cream styles. Historical names share one
    // legible palette, independent of snow, terrain colours and political mode.
    const bool ink_labels = opt.style.winter > 0.0f;
    const bool historical_labels = named_registry || polities.active();
    const LabelStyle label_style = historical_labels ? legible_label_style()
                                                    : ink_labels ? ink_label_style() : LabelStyle{};
    const LabelTheme label_theme = historical_labels ? legible_label_theme()
                                                    : ink_labels ? ink_label_theme() : cream_label_theme();
    const auto historical_label_set = [&](const SdfAtlas& atlas) {
        std::vector<std::string> region_names(polities.polities.size() + 1);
        for (std::size_t k = 0; k < polities.polities.size(); ++k) {
            region_names[k + 1] = ui_loc.format(polities.polities[k].name_key);
        }
        return make_named_map_labels(map, picker, atlas,
                                     named_registry ? m1_province_names() : std::span<const std::string>{},
                                     polities.province_polity, region_names, settlements);
    };
    std::vector<double> label_cpu_ms;  // --bench: CPU time of the label pass (layout + quad recording) per frame
    // Capture mode (E5-A14): the test labels of the generated demo map are a debugging aid, not map content.
    const bool want_labels = !opt.no_labels && (opt.labels_mode == 1 || (opt.labels_mode < 0 && !(opt.capture && !m1)));
    if (want_labels) {
        const std::filesystem::path label_font =
            font_dir / "pt-serif" / (ink_labels || historical_labels ? "PT_Serif-Web-Regular.ttf"
                                                                    : "PT_Serif-Web-Bold.ttf");
        for (const std::filesystem::path& font : std::vector<std::filesystem::path>{label_font}) {
            if (!std::filesystem::exists(font)) {
                continue;
            }
            auto atlas = build_sdf_atlas(font);
            if (!atlas) {
                PAT_LOG_WARN("spike", "labels: {}", atlas.error().message);
                break;
            }
            MapLabelSet set;
            if (historical_labels) {
                set = historical_label_set(atlas.value());
            } else {
                set = make_test_map_labels(map, geometry, picker, atlas.value());
            }
            PAT_LOG_INFO("spike", "labels: {} provinces + {} regions", set.province_labels, set.region_labels);
            auto created_labels = MapLabelRenderer::create(*renderer, std::move(atlas).value(), std::move(set));
            if (created_labels) {
                labels = std::move(created_labels).value();
            } else {
                PAT_LOG_WARN("spike", "labels: {}", created_labels.error().message);
            }
            break;
        }
    }

    // ---- simulation on its own thread (E1): the UI only ever reads published snapshots
    auto session = preview ? preview->session
                         : succession ? pat::content::SessionContent::succession_v3()
                         : m1 ? pat::content::SessionContent::from_scenario(*m1)
                         : family_world ? pat::content::SessionContent::dynasty_v1()
                                        : pat::content::SessionContent::demo();
    const auto default_marriage_rules = pat::sim::MarriageRules::defaults();
    const auto legacy_marriage_rules =
        pat::content::succession_marriage_rules(pat::content::kSuccessionScenarioKey);
    const auto marriage_rules = [&]() -> const pat::sim::MarriageRules& {
        if (session.marriage_rules) {
            return *session.marriage_rules;
        }
        return session.succession_scenario_key == pat::content::kSuccessionScenarioKey ? *legacy_marriage_rules
                                                                                       : default_marriage_rules;
    };
    pat::sim::RunnerConfig pacing;
    if (succession) {
        // Two game years in about 24 minutes at the first speed, plus time spent at family councils.
        pacing.days_per_second[static_cast<std::size_t>(pat::sim::Speed::X1)] = 0.5;
    }
    pacing.pause_on_events = family_play;
    pacing.pause_on_game_end = campaign;
    pat::sim::World* scenario_world = preview ? &preview->world
                                   : m1 ? &m1->world : family_world ? &*family_world : nullptr;
    const auto world_provinces = scenario_world ? scenario_world->provinces().size() : map.province_list.size();
    std::unique_ptr<pat::sim::SimulationRunner> runner;
    // installed_rules() intentionally excludes event sets, which can be reloaded in M1 developer mode.
    // Pin the immutable family event definitions before handing each new or restored simulation to its thread.
    std::shared_ptr<const pat::sim::events::EventSet> family_events;
    const auto make_scenario_runner = [&](pat::sim::Simulation&& simulation) {
        if (family_play) {
            family_events = simulation.event_set();
        }
        return std::make_unique<pat::sim::SimulationRunner>(std::move(simulation), pacing);
    };
    std::shared_ptr<const pat::sim::events::EventSet> dev_events;
    const auto install_dev_events = [&](pat::sim::Simulation& simulation) {
        simulation.set_developer_mode(true);
        pat::sim::events::DispatchConfig event_config;
        event_config.traits = session.traits;
        event_config.economy = session.economy_rules;
        pat::sim::install_event_systems(simulation, dev_events, pat::sim::events::Catalog::standard(),
                                       std::move(event_config));
    };
    std::shared_ptr<const pat::sim::World> world_snapshot;
    std::optional<pat::spike::LiveEventDemo> live_event;
    if (opt.live_event) {
        live_event.emplace();
        auto started = live_event->start(PATRIARCH_SPIKE_EVENT_DEMO_DIR,
                                         ui_loc,
                                         kSimulationSeed,
                                         static_cast<std::uint32_t>(map.province_list.size()),
                                         static_cast<pat::sim::Speed>(opt.sim_speed));
        if (!started) {
            PAT_LOG_ERROR("spike", "event demo: {}", started.error().message);
            return 1;
        }
        runner = std::move(started).value();
    } else if (!opt.no_sim) {
        if (scenario_world) {
            auto simulation = pat::content::assemble_session(session, std::move(*scenario_world));
            if (reload_m1) {
                pat::data::DirectorySource source(opt.data_root);
                auto definitions = pat::content::load_m1_definitions(source, map, map_keys);
                if (!definitions) {
                    PAT_LOG_ERROR("spike", "Dev events: {}", definitions.error().message);
                    return 1;
                }
                auto compiled = pat::content::build_dev_event_set(definitions.value());
                if (!compiled) {
                    PAT_LOG_ERROR("spike", "Dev events: {}", compiled.error().message);
                    return 1;
                }
                dev_events = compiled.value();
                install_dev_events(simulation);
            }
            runner = make_scenario_runner(std::move(simulation));
        } else {
            pat::sim::demo::Config sim_config;
            sim_config.seed = kSimulationSeed;
            sim_config.dynasties = 14;
            sim_config.provinces = static_cast<std::uint32_t>(map.province_list.size());
            sim_config.characters_per_dynasty = 8;
            runner = std::make_unique<pat::sim::SimulationRunner>(pat::sim::demo::make_simulation(sim_config));
        }
        runner->start();
        runner->set_speed(static_cast<pat::sim::Speed>(opt.sim_speed));
        if (family_play) {
            world_snapshot = runner->latest_snapshot();
        }
    } else if (scenario_world) {
        world_snapshot = std::make_shared<const pat::sim::World>(std::move(*scenario_world));
    }
    std::uint64_t seen_version = ~static_cast<std::uint64_t>(0);
    std::vector<std::uint32_t> last_owner_palette;
    std::vector<std::uint32_t> last_mood_palette;
    pat::sim::CharacterId shown_character = live_event ? live_event->head() : pat::sim::CharacterId{};
    float character_refresh = 1.0e9f;  // refresh the window on the first frame

    std::unique_ptr<UiContext> ui;
    bool character_visible = false;  // the demo window opens on the dynasty entry or F3, not by default (UI-D13, #476)
    std::unique_ptr<pat::ui::TooltipManager> tooltips;  // after `character`: destroyed first
    std::unique_ptr<pat::ui::CharacterWindow> character;  // declared after `ui`: destroyed first
    std::unique_ptr<pat::ui::FamilyTreeWindow> family;
    std::unique_ptr<pat::ui::HouseCouncilWindow> house_book;
    std::unique_ptr<pat::spike::CouncilDialog> council;
    std::unique_ptr<pat::spike::RelationDialog> relations;
    std::unique_ptr<pat::spike::FeudToasts> feud_toasts;
    std::unique_ptr<pat::spike::JournalSession> journal;
    std::unique_ptr<pat::spike::ArmyWindows> army_windows;
    std::unique_ptr<pat::spike::TreasuryWindows> treasury_windows;
    auto speed_before_review = pat::sim::Speed::Paused;
    pat::ui::FamilyId review_from_character;
    // Loading a different session resets the queue separately. Every publication inside the
    // current session, including a completed order between frames, advances the same baseline.
    const auto adopt_world = [&](std::shared_ptr<const pat::sim::World> latest) {
        if (latest && latest != world_snapshot) {
            if (feud_toasts && world_snapshot) {
                feud_toasts->publish(*world_snapshot, *latest);
            }
            if (journal && world_snapshot) {
                journal->publish(*world_snapshot, *latest);
            }
            if (army_windows && world_snapshot) {
                army_windows->observe(*world_snapshot, *latest);
            }
            world_snapshot = std::move(latest);
        }
    };
    const auto reviewing_order = [&] {
        return (council && council->visible()) || (relations && relations->visible()) ||
               (army_windows && army_windows->reviewing()) || (treasury_windows && treasury_windows->reviewing());
    };
    bool council_decision_applied = false;
    pat::sim::DynastyId book_dynasty;
    pat::sim::CharacterId family_root;
    std::uint64_t family_version = ~std::uint64_t{0};
    std::unique_ptr<pat::ui::ProvinceWindow> province;    // selected holding, likewise
    bool province_open = false;
    std::uint16_t selected = interactive(static_cast<std::uint16_t>(std::clamp(opt.select_id, 0, 65535)));
    std::uint16_t plate_anchor_id = 0;
    std::optional<Vec3> plate_world_anchor;  // map geometry is fixed; do not rescan concave provinces every frame
    bool province_dirty = true;
    std::uint64_t province_seen_version = ~static_cast<std::uint64_t>(0);
    const auto province_default_rules = pat::sim::economy::EconomyRules::defaults();
    const auto selected_estate = [&] {
        if (selected == 0)
            return pat::sim::ProvinceId{};
        if (map_to_world.empty())
            return pat::sim::ProvinceId(static_cast<std::uint32_t>(selected - 1));
        return selected < map_to_world.size() ? map_to_world[selected] : pat::sim::ProvinceId{};
    };
    std::unique_ptr<pat::ui::TimeBar> time_bar;           // likewise
    std::unique_ptr<pat::ui::HudWindow> hud;              // likewise
    std::unique_ptr<pat::ui::CreditsWindow> credits;      // likewise: the "Титры" window, opened from the menu
    std::unique_ptr<pat::ui::ComponentGallery> gallery;   // likewise: the page of the shared components (--gallery)
    std::optional<pat::spike::SuccessionCard> decision;
    struct StoryPause {
        pat::sim::Speed resume;
        bool from_review;
        std::optional<std::int64_t> choice_tick;
    };
    std::optional<StoryPause> story_pause;
    int last_council_day = -1;
    using MarriageWindows = pat::spike::MarriageWindows;
    struct PendingDecision {
        std::future<pat::sim::RunnerDecision> result;
        pat::spike::DecisionComplete complete;
    };
    std::optional<PendingDecision> decision_sent;
    std::unique_ptr<pat::ui::GoalWindow> goals;
    using CourtWindows = pat::spike::CrisisWindows;
    std::unique_ptr<CourtWindows> court_windows;
    std::unique_ptr<pat::ui::AiWindow> ai_window;
    std::shared_ptr<const pat::sim::World> ai_world;
    std::optional<std::uint32_t> ai_house;
    bool pending_ai_close = false;
    std::optional<pat::sim::Speed> before_campaign_sheet;
    std::shared_ptr<const pat::sim::World> goals_world;
    std::unique_ptr<pat::ui::SummaryWindow> summary;
    auto last_result = pat::sim::game::GameStatus::None;
    std::uint8_t last_result_flags = 0;
    const auto summary_due = [&] {
        return campaign && world_snapshot &&
               pat::sim::game::reached_game_end(last_result, last_result_flags, world_snapshot->game().setup);
    };
    bool quit_after_decision = false;
    std::optional<pat::sim::Speed> deferred_resume_speed;
    const auto resume_after_dialog = [&](pat::sim::Speed speed) {
        if (quit_after_decision) {
            // The confirmation can be cancelled. Hand off the previous speed without running a day.
            deferred_resume_speed = speed;
        } else {
            runner->set_speed(summary_due() ? pat::sim::Speed::Paused : speed);
        }
    };
    const auto submit_decision = [&](const pat::sim::Command& command, pat::spike::DecisionComplete done = {},
                                     const std::shared_ptr<const pat::sim::World>& before_orders = {}) {
        const auto reject = [&] {
            if (ui) {
                ui->set_activation_feedback(std::nullopt);
            }
            return false;
        };
        if (decision_sent || !runner || reviewing_order() != static_cast<bool>(before_orders)) {
            return reject();
        }
        auto future = before_orders ? runner->submit_reviewed_decision(command, before_orders)
                                    : runner->submit_decision(command);
        if (!future.valid()) {
            return reject();
        }
        // Block save/restore until the exact command has crossed a simulation boundary.
        decision_sent.emplace(PendingDecision{std::move(future), std::move(done)});
        if (ui) {
            ui->notify_activation(UiContext::Activation::Confirm);
        }
        return true;
    };
    std::unique_ptr<pat::ui::EventWindow> event_window;   // likewise: the important event (--event), UI-D07
#ifdef PAT_SPIKE_HAS_COURT_DIALOGS
    std::unique_ptr<pat::ui::CourtDialogs> court_dialogs;  // likewise: the court windows of the teaser scenes
#endif
    int speed_before_event = 0;                           // the speed the open event paused the game at (0: it did not)
    std::unique_ptr<MenuMusic> menu_music;
    const auto menu_music_volume = [&window](const pat::ui::SettingsModel& volume) {
        return MenuMusic::Volume{volume.master_volume,
                                 volume.music_volume,
                                 volume.mute_unfocused,
                                 window.has_input_focus(),
                                 volume.interface_volume};
    };
    std::int64_t menu_quit_deadline_ns = 0;
    std::unique_ptr<pat::game::MenuRestore> menu_restore;
    std::unique_ptr<pat::game::MenuCampaign> menu_campaign;
    std::optional<pat::content::SessionContent> prepared_session;
    std::unique_ptr<pat::game::LoadResult> prepared_save;
    std::unique_ptr<pat::ui::MenuWindow> menu;            // likewise: the start menu (--menu), UI-D12
    std::unique_ptr<pat::spike::PauseSession> pause_session;
    const auto play_interface_sound = [&](UiContext::Activation activation) {
        if (ui) {
            ui->notify_activation(activation);
        }
    };
    std::unique_ptr<pat::ui::AgendaPanel> agenda;    // likewise: "Дела рода" over the map (UI-D05)
    std::unique_ptr<pat::ui::MapOverlays> overlays;  // likewise: season badge, realm caption, plate, minimap
    std::string succession_region;
    std::string overview_land_fill;                  // SVG fills of the minimap, from the theme tokens
    std::string overview_owned_fill;
    std::function<void()> refresh_overlay_map;  // rebuilds the minimap pictures and the realm anchor
    Vec3 realm_center{};                        // middle of the player's provinces (map pixels)
    bool has_realm = false;
    pat::content::CreditsList credits_list;               // data/credits, read once (and again on a reload)
    bool hud_visible = true;
    bool agenda_open = false;
    std::unique_ptr<MarriageWindows> marriage;
    auto speed_before_marriage = pat::sim::Speed::Paused;
    const auto manual_marriages = [&] {
        return family_play && world_snapshot &&
               pat::content::has_manual_marriages(world_snapshot->game().setup.scenario_key);
    };
    const auto refresh_agenda = [&] {
        if (agenda) {
            agenda->show(hud_visible && agenda_open);
        }
    };
    const auto current_hud_options = [&] {
        const auto rules = runner ? runner->installed_rules() : pat::sim::CommandContent{};
        pat::game::HudOptions options;
        options.loc = &ui_loc;
        options.rules = session.economy_rules.get();
        if (named_registry) {
            options.province_name = province_label;
        }
        options.influence = rules.influence;
        options.marriage = rules.marriage ? rules.marriage : &marriage_rules();
        return options;
    };
    const auto family_hud = [&] {
        const auto house = pat::game::viewpoint_dynasty(*world_snapshot);
        if (!campaign) {
            return pat::game::succession_hud(ui_loc, *world_snapshot, current_hud_options());
        }
        auto state = pat::game::make_hud(*world_snapshot, house, current_hud_options());
        state.house = pat::game::campaign_house_name(*preview->definition, *world_snapshot, house, ui_loc, true);
        return state;
    };
    const auto update_affairs = [&] {
        if (!family_play || !hud || !agenda || !world_snapshot) {
            return;
        }
        auto state = family_hud();
        const bool available = manual_marriages();
        hud->set_nav_available("agenda", available);
        if (available) {
            const auto* policy = runner ? runner->installed_rules().faith : nullptr;
            const pat::game::MarriageDisplayNames names(ui_loc, *world_snapshot, nullptr, campaign_definition);
            const auto view = pat::game::negotiation_state_view(
                ui_loc, *world_snapshot, marriage_rules(), pat::game::viewpoint_dynasty(*world_snapshot),
                policy, &names);
            agenda->set_snapshot(pat::game::marriage_agenda(view));
            if (agenda->attention_count() > 0) {
                state.alerts.push_back({"ui.marriage_inbox.attention", pat::ui::AlertTone::Attention});
            }
        } else {
            agenda->set_snapshot({});
        }
        hud->set_snapshot(state);
    };
    const auto update_book = [&] {
        auto view = pat::game::house_council_snapshot(
            ui_loc, *world_snapshot, book_dynasty, session.succession, &marriage_rules(), nullptr, campaign_definition);
        if (council_decision_applied && view.status.empty()) {
            view.status = ui_loc.format("house.council.applied");
        }
        house_book->set_snapshot(view);
        if (relations) {
            relations->update_book(*house_book, world_snapshot, book_dynasty);
        }
    };
    const auto show_character = [&](pat::ui::FamilyId id) {
        const pat::sim::CharacterId target(id.value());
        if (!character || !world_snapshot || !world_snapshot->exists(target)) {
            return;
        }
        shown_character = target;
        character_refresh = 1.0e9f;
        if (house_book && house_book->visible()) {
            house_book->hide();
        }
        if (family) {
            family->show(false);
        }
        if (tooltips) {
            tooltips->close_all();
        }
        if (province && province_open) {
            province_open = false;
            province->show(false);
        }
        character_visible = true;
        character->show(true);
        if (hud) {
            hud->set_active_nav("dynasty");
        }
    };
    const auto show_family = [&](pat::sim::CharacterId focus) {
        if (!family || !world_snapshot) {
            return;
        }
        const auto snapshot = pat::game::family_tree_snapshot(
            ui_loc, *world_snapshot, focus, &marriage_rules(), &session.succession, campaign_definition);
        family_root = pat::sim::CharacterId(snapshot.focus.value());
        if (house_book && house_book->visible()) {
            house_book->hide();
        }
        family->set_snapshot(snapshot);
        family->focus(snapshot.focus);
        character_visible = false;
        character->show(false);
        if (tooltips) {
            tooltips->close_all();
        }
        family->show(true);
        if (hud) {
            hud->set_active_nav("dynasty");
        }
    };
    const auto open_book = [&](bool chronicle) {
        if (!world_snapshot || !world_snapshot->dynasty_mode() || !family || !house_book) {
            return;
        }
        // A relative can change houses during a wedding. Keep the book on the house opened.
        book_dynasty = world_snapshot->exists(family_root)
                           ? world_snapshot->characters().dynasty[family_root.index()]
                           : pat::game::viewpoint_dynasty(*world_snapshot);
        if (tooltips) {
            tooltips->close_all();
        }
        family->show(false);
        council_decision_applied = false;
        update_book();
        using Page = pat::ui::HouseCouncilWindow::Page;
        house_book->open(chronicle ? Page::Chronicle : Page::Council);
    };
    const auto review_order = [&](pat::ui::FamilyId origin, auto open) {
        if (!runner || decision_sent || decision || reviewing_order() ||
            (marriage && marriage->visible()) || (pause_session && pause_session->active())) {
            return;
        }
        speed_before_review = runner->speed();
        runner->set_speed(pat::sim::Speed::Paused);
        if (!open()) {
            runner->set_speed(speed_before_review);
            speed_before_review = pat::sim::Speed::Paused;
            return;
        }
        review_from_character = origin;
        council_decision_applied = false;
        if (tooltips) {
            tooltips->close_all();
        }
        if (origin.valid()) {
            character_visible = false;
            character->show(false);
        } else {
            house_book->hide();
        }
    };
    const auto review_council = [&](pat::sim::DynastyId house, pat::ui::FamilyId appointee) {
        review_order(appointee, [&] { return council && council->open(house, appointee); });
    };
    const auto close_inspectors = [&] {
        if (family->visible()) {
            family->show(false);
        }
        if (house_book && house_book->visible()) {
            house_book->hide();
        }
        if (tooltips) {
            tooltips->close_all();
        }
        character_visible = false;
        character->show(false);
    };
    // A real E11 offer and the dated councils share the same modal and input lock.
    const auto show_card = [&](pat::spike::SuccessionCard card) {
        close_inspectors();
        decision = std::move(card);
        event_window->show_event(decision->snapshot);
    };
    const auto show_story = [&](pat::sim::Speed resume, bool from_review,
                                std::optional<std::uint32_t> requested = {}) {
        if (!family_play || !runner || !event_window || !world_snapshot ||
            summary_due() || (summary && summary->visible()) || world_snapshot->event_state().queue.empty()) {
            return false;
        }
        auto card = pat::spike::pending_succession_event(ui_loc, *world_snapshot, family_events.get(),
                                                          campaign_definition, requested,
                                                          runner->installed_rules().marriage, opt.dev);
        if (!card) {
            return false;
        }
        runner->set_speed(pat::sim::Speed::Paused);
        story_pause = StoryPause{resume, from_review, std::nullopt};
        show_card(std::move(*card));
        return true;
    };
    const auto refresh_goals = [&] {
        if (goals && world_snapshot && goals_world != world_snapshot) {
            goals->update(pat::game::build_goal_view(ui_loc, *world_snapshot, session.game_rules));
            goals_world = world_snapshot;
        }
    };
    const auto campaign_names = [&](const pat::sim::World& world) {
        pat::game::CampaignViewNames names;
        names.names = &named_registry->ids();
        names.events = family_events.get();
        names.campaign = campaign_definition;
        names.house = [&](pat::sim::DynastyId id) {
            return pat::game::campaign_house_name(*campaign_definition, world, id, ui_loc);
        };
        return names;
    };
    const auto court_context = [&](const pat::sim::World& world) {
        return pat::game::CrisisContext{ui_loc, world, pat::sim::game::player_dynasty(world),
                                        runner->installed_rules(), session.campaign_portfolios(),
                                        campaign_names(world), province_label(world.army().meta.capital)};
    };
    const auto economy_options = [&](const pat::sim::World& world) {
        pat::game::EconomyViewOptions options;
        options.campaign = campaign_definition;
        options.province_name = [&](pat::sim::ProvinceId province_id) -> std::string {
            if (succession)
                return pat::game::succession_holding_name(ui_loc, province_id);
            return province_label(province_id);
        };
        if (succession) {
            options.dynasty_name = [&](pat::sim::DynastyId dynasty) {
                return pat::game::succession_house_name(ui_loc, dynasty);
            };
        } else if (campaign) {
            options.dynasty_name = campaign_names(world).house;
            options.court_rules = session.court_rules.get();
            options.traits = session.traits.get();
        } else if (opt.lang == "en") {
            options.dynasty_name = [&](pat::sim::DynastyId dynasty) {
                return pat::spike::teaser_latin_house(pat::game::dynasty_name(dynasty));
            };
        }
        return options;
    };
    const auto preview_treasury = [&](const pat::sim::World& world, pat::ui::TreasurySelection choice) {
        const auto options = economy_options(world);
        return pat::game::preview_treasury(
            {ui_loc, world, pat::sim::game::player_dynasty(world), *session.economy_rules, options}, choice);
    };
    const auto army_context = [&](const pat::sim::World& world) {
        return pat::game::ArmyContext{ui_loc, world, pat::sim::game::player_dynasty(world),
                                      runner->installed_rules(), campaign_names(world), province_label};
    };
    const auto focus_province = [&](pat::sim::ProvinceId place) {
        if (!place.valid())
            return;
        const auto raster = std::ranges::find(map_to_world, place);
        if (raster != map_to_world.end()) {
            const auto id = static_cast<std::uint16_t>(raster - map_to_world.begin());
            if (const auto* holding = map.province(id)) {
                camera.set_focus(static_cast<float>(holding->centroid_x), static_cast<float>(holding->centroid_y));
            }
        }
    };
    const auto begin_campaign_sheet = [&](bool inbox = false) {
        if (!(campaign || (inbox && family_play)) || !runner || before_campaign_sheet || decision_sent ||
            decision || reviewing_order() ||
            (marriage && marriage->visible()) || menu->visible() || pause_session->active() ||
            (summary && summary->visible()) || !world_snapshot || !pat::sim::game::has_game(*world_snapshot)) {
            return false;
        }
        before_campaign_sheet = runner->speed();
        runner->set_speed(pat::sim::Speed::Paused);
        adopt_world(runner->latest_snapshot());
        if (summary_due()) {
            before_campaign_sheet.reset();
            return false;
        }
        close_inspectors();
        agenda_open = false;
        refresh_agenda();
        hud->set_active_nav({});
        return true;
    };
    const auto reset_campaign_sheet = [&] {
        if (goals)
            goals->show(false);
        if (court_windows)
            court_windows->reset();
        if (army_windows)
            army_windows->reset();
        if (treasury_windows)
            treasury_windows->reset();
        if (journal)
            journal->reset();
        if (ai_window && ai_window->visible())
            ai_window->show(false);
        ai_world.reset();
        ai_house.reset();
        pending_ai_close = false;
        goals_world.reset();
        if (hud && (hud->active_nav() == "court" || hud->active_nav() == "intrigue" ||
                    hud->active_nav() == "army" || hud->active_nav() == "chronicle"))
            hud->set_active_nav({});
        return std::exchange(before_campaign_sheet, std::nullopt);
    };
    const auto leave_campaign_sheet = [&](CourtWindows::Exit outcome) {
        if (tooltips)
            tooltips->close_all();
        goals_world.reset();
        if (before_campaign_sheet && !decision_sent) {
            auto prior = *std::exchange(before_campaign_sheet, std::nullopt);
            adopt_world(runner->latest_snapshot());
            hud->set_active_nav({});
            if (outcome == CourtWindows::Exit::StayPaused) {
                prior = pat::sim::Speed::Paused;
            } else if (outcome == CourtWindows::Exit::Continue && prior == pat::sim::Speed::Paused) {
                prior = pat::sim::Speed::X1;
            }
            if (!show_story(prior, false)) {
                const bool notice = pat::sim::events::autopause_pending(*world_snapshot);
                resume_after_dialog(notice ? pat::sim::Speed::Paused : prior);
            }
        }
    };
    const auto leave_goals = [&] { leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed); };
    const auto open_player_journal = [&] {
        if (journal) {
            (void)journal->open();
        } else if (!family_play && !decision_sent && !decision) {
            agenda_open = false;
            refresh_agenda();
            show_family({});
            open_book(true);
        }
    };
    const auto open_court = [&](CourtWindows::Page page) {
        if (court_windows && begin_campaign_sheet()) {
            if (court_windows->open(page, world_snapshot)) {
                hud->set_active_nav(court_windows->active_nav());
            } else {
                leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed);
            }
        }
    };
    const auto open_treasury = [&](pat::ui::TreasurySelection choice) {
        if (!treasury_windows || !session.economy_rules || story_pause || !begin_campaign_sheet())
            return;
        const auto player = pat::sim::game::player_dynasty(*world_snapshot);
        if ((choice.page == pat::ui::TreasuryPage::Projects &&
             !pat::game::can_manage_estate(*world_snapshot, player, pat::sim::ProvinceId(choice.province))) ||
            !treasury_windows->open(world_snapshot, choice)) {
            province_dirty = true;
            leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed);
            return;
        }
        if (province && province_open) {
            province_open = false;
            province->show(false);
        }
    };
    const auto open_army = [&](bool urgent = false) {
        if (army_windows && begin_campaign_sheet()) {
            if (army_windows->open(world_snapshot, urgent)) {
                hud->set_active_nav("army");
            } else {
                leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed);
            }
        }
    };
    const auto finish_review = [&](bool applied, bool conflicts) {
        const auto origin = std::exchange(review_from_character, pat::ui::FamilyId{});
        if (origin.valid()) {
            if (applied && !conflicts) {
                show_family(pat::sim::CharacterId(origin.value()));
            } else {
                show_character(origin);
            }
        } else {
            council_decision_applied = applied && !conflicts;
            update_book();
            if (conflicts) {
                house_book->resume_conflicts();
            } else {
                house_book->resume_council();
            }
        }
        resume_after_dialog(speed_before_review);
        speed_before_review = pat::sim::Speed::Paused;
    };
    const auto return_from_review = [&](bool applied, bool conflicts) {
        adopt_world(runner->latest_snapshot());
        // Dismiss the receipt before the story. Do not restart the clock between the two windows.
        if (conflicts && show_story(speed_before_review, true)) {
            return;
        }
        finish_review(applied, conflicts);
    };
    const auto finish_story = [&] {
        const auto pause = *story_pause;
        story_pause.reset();
        event_window->close();
        decision.reset();
        if (pause.from_review) {
            finish_review(false, true);
        } else {
            resume_after_dialog(pause.resume);
        }
    };
    const auto open_marriage = [&](pat::ui::FamilyId member, MarriageWindows::Page page) {
        if (!manual_marriages() || !marriage || decision_sent || decision || !runner ||
            reviewing_order() || !marriage->open(world_snapshot, member, page)) {
            return false;
        }
        // The player can read the exact offer and compare terms without losing days.
        speed_before_marriage = runner->speed();
        runner->set_speed(pat::sim::Speed::Paused);
        agenda_open = false;
        refresh_agenda();
        family->show(false);
        character_visible = false;
        character->show(false);
        if (province && province_open) {
            province_open = false;
            province->show(false);
        }
        if (tooltips) {
            tooltips->close_all();
        }
        return true;
    };
    const auto return_from_marriage = [&](MarriageWindows::Page page, pat::ui::FamilyId member) {
        if (tooltips) {
            tooltips->close_all();
        }
        if (page == MarriageWindows::Page::Agenda) {
            agenda_open = true;
            refresh_agenda();
            hud->set_active_nav("agenda");
        } else if (page == MarriageWindows::Page::Tree) {
            show_family(pat::sim::CharacterId(member.value()));
        } else {
            show_character(member);
        }
        resume_after_dialog(speed_before_marriage);
        speed_before_marriage = pat::sim::Speed::Paused;
    };
    // The map readout of the demo panel (demo_fps.rml); looked up by element id, as a hot reload recreates documents.
    const auto find_demo_readout = [&]() -> Rml::ElementDocument* {
        for (int i = 0; ui && i < ui->context()->GetNumDocuments(); ++i) {
            Rml::ElementDocument* d = ui->context()->GetDocument(i);
            if (d->GetElementById("demo-fps") != nullptr) {
                return d;
            }
        }
        return nullptr;
    };
    const auto populate_demo = [&](Rml::ElementDocument* doc) {
        if (doc == nullptr) {
            return;
        }
        if (Rml::Element* list = doc->GetElementById("list")) {
            std::string rml;
            for (int i = 1; i <= 1000; ++i) {
                rml += "<div class=\"row" + std::string(i % 2 != 0 ? " odd" : "") + "\">" + std::to_string(i) +
                       ". Иван Петрович Боярский, стольник</div>";
            }
            list->SetInnerRML(rml);
        }
    };
    if (!opt.no_ui) {
        UiDesc ud;
        ud.size = renderer->size();
        ud.ui_scale = ui_scale;
        ud.cursor_directory = std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR).parent_path() / "cursors";
        // The first file is also the fallback face for glyphs a font lacks.
        for (const char* font : {"pt-serif/PT_Serif-Web-Regular.ttf", "pt-serif/PT_Serif-Web-Bold.ttf",
                                 "pt-sans-caption/PT_Sans-Caption-Web-Regular.ttf",
                                 "pt-sans-caption/PT_Sans-Caption-Web-Bold.ttf"}) {
            ud.font_files.push_back(font_dir / font);
        }
        auto ui_result = UiContext::create(*renderer, opt.hidden ? nullptr : &window, ud);
        if (!ui_result) {
            PAT_LOG_ERROR("spike", "UI: {}", ui_result.error().message);
            return 1;
        }
        ui = std::move(ui_result).value();
        ui->set_activation_handler([&](UiContext::Activation activation) {
            if (!menu_music) {
                return;
            }
            // Read after the action: Apply/Cancel and live slider previews affect this cue too.
            const auto& volume = menu && menu->visible() ? menu->pending_settings() : settings_file.model;
            menu_music->set_volume(menu_music_volume(volume));
            MenuMusic::Sound sound = MenuMusic::Sound::Click;
            switch (activation) {
                case UiContext::Activation::Click: sound = MenuMusic::Sound::Click; break;
                case UiContext::Activation::Paper: sound = MenuMusic::Sound::Paper; break;
                case UiContext::Activation::Confirm: sound = MenuMusic::Sound::Confirm; break;
                case UiContext::Activation::Pause: sound = MenuMusic::Sound::Pause; break;
                case UiContext::Activation::Resume: sound = MenuMusic::Sound::Resume; break;
                case UiContext::Activation::Speed: sound = MenuMusic::Sound::Speed; break;
            }
            menu_music->play(sound);
        });
        // The theme "Rodovaya kantselyariya": stylesheets use tokens of data/ui/theme.pd (docs/dev/ui-design.md).
        auto theme = pat::ui::load_theme(opt.data_root / "ui" / "theme.pd");
        if (!theme) {
            PAT_LOG_ERROR("spike", "{}", theme.error().message);
            return 1;
        }
        if (const pat::ui::ThemeColor* land = theme.value().find_color("rule")) {
            overview_land_fill = pat::ui::color_hex(*land);
        }
        if (const pat::ui::ThemeColor* owned = theme.value().find_color("success")) {
            overview_owned_fill = pat::ui::color_hex(*owned);
        }
        pat::ui::install_theme(*ui, std::make_shared<const pat::ui::Theme>(std::move(theme).value()));
        if (!m1 || !opt.ui_scene.empty()) {  // the teaser scenes also show the character window over the m1 world
            const std::filesystem::path ui_dir = PATRIARCH_SPIKE_UI_DIR;
            Rml::ElementDocument* doc = ui->load_document(ui_dir / "demo.rml");
            if (doc != nullptr) {
                populate_demo(doc);
                doc->Hide();  // the plain demo panel is toggled with F2
                if (Rml::ElementDocument* readout = ui->load_document(ui_dir / "demo_fps.rml")) {
                    readout->Hide();
                }
            } else {
                PAT_LOG_WARN("spike", "UI demo document not found in '{}'", PATRIARCH_SPIKE_UI_DIR);
            }

            auto window_result = pat::ui::CharacterWindow::create(
                *ui, ui_dir / "character.rml", std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR), ui_loc);
            if (window_result) {
                character = std::move(window_result).value();
                character->set_snapshot(pat::ui::make_test_character(ui_loc, 7));  // replaced by a real character below
                auto tree = pat::ui::FamilyTreeWindow::create(
                    *ui, ui_dir / "family_tree.rml", std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR), ui_loc);
                if (!tree) {
                    PAT_LOG_ERROR("spike", "family tree: {}", tree.error().message);
                    return 1;
                }
                family = std::move(tree).value();
                family->set_close_handler([&] {
                    if (hud) {
                        hud->set_active_nav({});
                    }
                });
                family->set_open_handler(show_character, true);
                auto book = pat::ui::HouseCouncilWindow::create(
                    *ui, ui_dir / "house_council.rml", std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR), ui_loc);
                if (!book) {
                    PAT_LOG_ERROR("spike", "house council: {}", book.error().message);
                    return 1;
                }
                house_book = std::move(book).value();
                house_book->set_open_handler(show_character);
                house_book->set_close_handler([&] {
                    if (tooltips) {
                        tooltips->close_all();
                    }
                    // Restore this tree and its selection, including any branch the player collapsed.
                    family_version = ~std::uint64_t{0};
                    character_refresh = 1.0e9f;
                    family->show(true);
                });
                family->set_book_handler(open_book);
                if (family_play) {
                    family->set_marriage_handler([&](pat::ui::FamilyId member) {
                        (void)open_marriage(member, MarriageWindows::Page::Tree);
                    });
                }
                character->set_education_handler(
                    [&](pat::ui::FamilyId child, std::uint8_t focus, pat::ui::FamilyId tutor) {
                        if (!runner || !world_snapshot || child.value() != shown_character.value()) {
                            return false;
                        }
                        auto command = pat::game::education_command(*world_snapshot, shown_character, focus, tutor);
                        return command && submit_decision(*command);
                    });
                character->set_command_handler([&](const std::string& id) {
                    if (id == "tree") {
                        show_family(shown_character);
                    } else if (id == "marry" && shown_character.valid()) {
                        (void)open_marriage(pat::ui::FamilyId(shown_character.value()), MarriageWindows::Page::Character);
                    } else if (family_play && id == "heir" && runner && world_snapshot) {
                        if (pat::spike::appointment(*world_snapshot, shown_character)) {
                            review_council(world_snapshot->game().setup.player,
                                           pat::ui::FamilyId(shown_character.value()));
                        }
                    } else {
                        PAT_LOG_INFO("spike", "character command: {}", id);
                    }
                });
                character->show(false);
            } else {
                PAT_LOG_WARN("spike", "character window: {}", window_result.error().message);
            }
        }
        {
            auto province_result = pat::ui::ProvinceWindow::create(
                *ui,
                std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "province.rml",
                std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                ui_loc);
            if (province_result) {
                province = std::move(province_result).value();
                if (character) {
                    province->set_owner_handler(show_character);
                }
                province->set_close_handler([&province_open, &tooltips] {
                    province_open = false;
                    if (tooltips) {
                        tooltips->close_all();
                    }
                });
            } else {
                PAT_LOG_WARN("spike", "province window: {}", province_result.error().message);
            }
        }
        {
            // Credits (UI-213): the entries come from data/credits, the window from credits.rml. The
            // The gear still opens credits in the standalone UI demos without an active game.
            pat::content::CreditsResult loaded_credits = pat::content::load_credits_content(ui_loc_source);
            if (loaded_credits) {
                credits_list = std::move(loaded_credits).value();
            } else {
                PAT_LOG_WARN("spike", "credits: {}", pat::content::format_errors(loaded_credits.error()));
            }
            auto credits_result = pat::ui::CreditsWindow::create(
                *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "credits.rml", ui_loc);
            if (credits_result) {
                credits = std::move(credits_result).value();
                credits->set_snapshot(pat::game::credits_snapshot(ui_loc, credits_list));
            } else {
                PAT_LOG_WARN("spike", "credits window: {}", credits_result.error().message);
            }
        }
        if (!opt.no_hud) {
            auto hud_result = pat::ui::HudWindow::create(*ui,
                                                         std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "hud.rml",
                                                         std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                         ui_loc);
            if (hud_result) {
                hud = std::move(hud_result).value();
                hud->set_snapshot(family_play ? family_hud() : pat::ui::make_test_hud());
                pat::ui::HudWindow* h = hud.get();
                pat::ui::CreditsWindow* credits_window = credits.get();
                h->set_nav_available("dynasty", family != nullptr);
                h->set_nav_available("chronicle", family_play);
                h->set_nav_available("army", false);
                h->set_nav_available("system", credits_window != nullptr);
                hud->set_nav_handler([h, credits_window, &show_family, &pause_session, &decision_sent, &marriage,
                                      &reviewing_order, &agenda_open, &refresh_agenda, &open_court, &open_player_journal,
                                      &open_army, &before_campaign_sheet, &ui, &play_interface_sound](const std::string& key) {
                    if (before_campaign_sheet || decision_sent || (marriage && marriage->visible()) || reviewing_order()) {
                        ui->set_activation_feedback(std::nullopt);
                        return;
                    }
                    if (key == "system" && pause_session) {
                        pause_session->open();
                    } else if (key == "system" && credits_window != nullptr) {
                        credits_window->toggle();
                        h->set_active_nav(h->active_nav() == "system" ? std::string_view{} : std::string_view("system"));
                    } else if (key == "agenda") {
                        agenda_open = !agenda_open;
                        refresh_agenda();
                        if (agenda_open || h->active_nav() == "agenda") {
                            h->set_active_nav(agenda_open ? "agenda" : "");
                        }
                    } else if (key == "chronicle") {
                        open_player_journal();
                    } else if (key == "court") {
                        open_court(CourtWindows::Page::Court);
                    } else if (key == "army") {
                        open_army();
                    } else if (key == "intrigue") {
                        open_court(CourtWindows::Page::Plots);
                    } else if (key == "dynasty") {
                        show_family({});
                    }
                    if (key != "system" || !pause_session) {
                        play_interface_sound(UiContext::Activation::Paper);
                    }
                    PAT_LOG_INFO("spike", "navigation: {}", key);
                });
                IMapView* map_view = view.get();
                h->set_mode_available("political", true);
                h->set_mode_available("relief", true);
                h->set_map_mode(opt.start_mode == static_cast<int>(MapMode::Terrain) ? "relief" : "political");
                hud->set_mode_handler([h, map_view, &ui, &play_interface_sound](const std::string& key) {
                    if (h->map_mode() == key) {
                        ui->set_activation_feedback(std::nullopt);
                        return;
                    }
                    map_view->set_mode(key == "relief" ? MapMode::Terrain
                                              : key == "stability" ? MapMode::Mood : MapMode::Owners);
                    h->set_map_mode(key);
                    play_interface_sound(UiContext::Activation::Click);
                });
            } else {
                PAT_LOG_WARN("spike", "HUD: {}", hud_result.error().message);
            }
        }
        if (hud) {
            // The short scenario uses the actual negotiation inbox. Other demo screens retain their preview.
            pat::ui::HudWindow* h = hud.get();
            auto agenda_result = pat::ui::AgendaPanel::create(*ui,
                                                              std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "agenda.rml",
                                                              std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                              ui_loc);
            if (agenda_result) {
                agenda = std::move(agenda_result).value();
                refresh_agenda();
                agenda->set_open_handler([h](const std::string& section) { h->press_nav(section); });
                if (family_play) {
                    update_affairs();
                    agenda->set_member_handler([&](pat::ui::FamilyId member) {
                        if (!decision_sent && !decision && !open_marriage(member, MarriageWindows::Page::Agenda)) {
                            // Outgoing proposals have no answer buttons. Show the family member instead.
                            agenda_open = false;
                            refresh_agenda();
                            show_character(member);
                        }
                    });
                    agenda->set_journal_handler(open_player_journal);
                } else {
                    h->set_nav_available("agenda", true);
                    agenda->set_snapshot(pat::ui::make_placeholder_agenda());
                    agenda->set_journal_handler([h] { h->press_nav("chronicle"); });
                }
            } else {
                PAT_LOG_WARN("spike", "agenda panel: {}", agenda_result.error().message);
            }
            auto overlays_result = pat::ui::MapOverlays::create(*ui,
                                                                std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "overlays.rml",
                                                                std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                                ui_loc);
            if (overlays_result) {
                overlays = std::move(overlays_result).value();
                OrbitCamera* cam = &camera;
                const float map_w = geometry.width;
                const float map_h = geometry.height;
                overlays->set_zoom_handler([cam](int direction) {
                    cam->set_distance(cam->distance() * (direction > 0 ? 0.8f : 1.25f));
                });
                overlays->set_jump_handler([cam, map_w, map_h](float fx, float fy) {
                    cam->set_focus(fx * map_w, fy * map_h);
                });
                refresh_overlay_map = [&]() {
                    const auto player_dynasty = world_snapshot ? pat::game::viewpoint_dynasty(*world_snapshot) : pat::sim::DynastyId{};
                    std::vector<std::uint8_t> owned;
                    if (world_snapshot) {
                        owned = pat::game::owned_provinces(*world_snapshot, map.province_list.size(), map_to_world,
                                                           player_dynasty);
                        if (family_play) {
                            const auto provinces = world_snapshot->provinces_of(player_dynasty);
                            succession_region = provinces.empty()
                                                    ? std::string{}
                                                    : campaign ? province_label(provinces.front())
                                                               : pat::game::succession_holding_name(ui_loc, provinces.front());
                        }
                    }
                    double sx = 0.0;
                    double sy = 0.0;
                    double sw = 0.0;
                    for (std::size_t id = 1; id < owned.size(); ++id) {
                        if (owned[id] != 0) {
                            if (const auto* p = map.province(static_cast<std::uint16_t>(id))) {
                                sx += static_cast<double>(p->centroid_x) * p->area_px;
                                sy += static_cast<double>(p->centroid_y) * p->area_px;
                                sw += p->area_px;
                            }
                        }
                    }
                    has_realm = sw > 0.0;
                    realm_center = has_realm ? Vec3{static_cast<float>(sx / sw), static_cast<float>(sy / sw), 0.0f} : Vec3{};
                    // The pictures are files in the temporary directory: an SVG of the land and one of the realm.
                    static int version = 0;
                    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "patriarch_spike_overview";
                    std::error_code ec;
                    std::filesystem::create_directories(dir, ec);
                    const auto write = [&](const std::filesystem::path& file, const std::string& text) {
                        std::ofstream out(file, std::ios::binary | std::ios::trunc);
                        out << text;
                    };
                    const std::filesystem::path land = dir / "land.svg";
                    const std::filesystem::path realm = dir / ("realm_" + std::to_string(++version) + ".svg");
                    write(land, pat::game::build_overview_svg(map, 444, overview_land_fill));
                    write(realm, pat::game::build_overview_svg(map, 444, overview_owned_fill, owned));
                    pat::ui::MinimapOverview overview;
                    overview.land = land;
                    overview.owned = realm;
                    overview.aspect = static_cast<float>(map.width) / static_cast<float>(std::max<std::uint32_t>(1, map.height));
                    overlays->set_overview(overview);
                };
                refresh_overlay_map();
            } else {
                PAT_LOG_WARN("spike", "map overlays: {}", overlays_result.error().message);
            }
        }
        if (runner) {
            auto bar = pat::ui::TimeBar::create(*ui,
                                                std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "timebar.rml",
                                                std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                ui_loc);
            if (bar) {
                time_bar = std::move(bar).value();
                pat::ui::TimeBar* tb = time_bar.get();
                time_bar->set_speed_handler([&runner, &reviewing_order, &marriage, &story_pause, &before_campaign_sheet,
                                             &court_windows, &open_court, &world_snapshot, &decision_sent, &summary,
                                             &play_interface_sound, tb](int speed) {
                    if (before_campaign_sheet || (summary && summary->visible()) || story_pause ||
                        reviewing_order() || (marriage && marriage->visible())) {
                        return;
                    }
                    if (court_windows && speed > 0) {
                        if (decision_sent)
                            return;
                        if (court_windows->attention_needed(world_snapshot, true)) {
                            open_court(CourtWindows::Page::Bulletin);
                            if (before_campaign_sheet)
                                before_campaign_sheet = static_cast<pat::sim::Speed>(speed);
                            return;
                        }
                    }
                    const auto previous = runner->speed();
                    const auto next = static_cast<pat::sim::Speed>(speed);
                    runner->set_speed(next);
                    tb->set_speed(speed);
                    if (previous != next) {
                        play_interface_sound(next == pat::sim::Speed::Paused ? UiContext::Activation::Pause
                                             : previous == pat::sim::Speed::Paused ? UiContext::Activation::Resume
                                                                                 : UiContext::Activation::Speed);
                    }
                });
            } else {
                PAT_LOG_WARN("spike", "time bar: {}", bar.error().message);
            }
        }
        // The scripted teaser cursor does not feed the tooltip manager: its tooltips would pop up in odd places.
        if ((character || province) && opt.ui_scene.empty()) {
            auto tooltip_result = pat::ui::TooltipManager::create(*ui, PATRIARCH_SPIKE_UI_DIR);
            if (tooltip_result) {
                tooltips = std::move(tooltip_result).value();
                pat::ui::CharacterWindow* window_ptr = character.get();
                pat::ui::ProvinceWindow* province_ptr = province.get();
                tooltips->set_icons_directory(std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR));
                tooltips->set_provider([window_ptr, province_ptr, &gallery, &event_window, &hud, &hud_visible,
                                        &house_book, &marriage, &settings_file, &court_windows, &army_windows,
                                        &agenda, &agenda_open](
                                           std::string_view key) -> const pat::ui::Explanation* {
                    if (settings_file.model.tooltips == 0) {
                        return nullptr;
                    }
                    if (marriage && marriage->visible()) {
                        return marriage->tooltip(key);
                    }
                    if (house_book && house_book->visible()) {
                        return house_book->tooltip(key);
                    }
                    if (court_windows && court_windows->visible()) {
                        return court_windows->tooltip(key);
                    }
                    if (army_windows && army_windows->visible()) {
                        return army_windows->tooltip(key);
                    }
                    if (hud && hud_visible) {
                        if (agenda && agenda_open && key.starts_with("agenda.")) {
                            return agenda->tooltip(key);
                        }
                        if (const auto* tip = hud->explanation(key)) {
                            return tip;
                        }
                    }
                    if (province_ptr != nullptr && province_ptr->visible()) {
                        if (const pat::ui::Explanation* e = province_ptr->explanation(key)) {
                            return e;
                        }
                    }
                    if (window_ptr != nullptr) {
                        if (const pat::ui::Explanation* e = window_ptr->explanation(key)) {
                            return e;
                        }
                    }
                    if (event_window) {
                        if (const pat::ui::Explanation* e = event_window->explanation(key)) {
                            return e;
                        }
                    }
                    return gallery ? gallery->explanation(key) : nullptr;
                });
            } else {
                PAT_LOG_WARN("spike", "tooltips: {}", tooltip_result.error().message);
            }
        }
        if (opt.gallery) {
            // Loaded last so that it covers the other documents.
            auto gallery_result =
                pat::ui::ComponentGallery::create(*ui,
                                                  std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "gallery.rml",
                                                  std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                  ui_loc);
            if (gallery_result) {
                gallery = std::move(gallery_result).value();
                if (opt.gallery_tips) {
                    gallery->set_page("tips");
                }
            } else {
                PAT_LOG_WARN("spike", "component gallery: {}", gallery_result.error().message);
            }
        }
        if (live_event) {
            auto result =
                pat::ui::EventWindow::create(*ui,
                                             std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "event.rml",
                                             std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                             ui_loc);
            if (!result) {
                PAT_LOG_ERROR("spike", "event demo window: {}", result.error().message);
                return 1;
            }
            event_window = std::move(result).value();
            event_window->set_close_on_choice(false);
            event_window->set_choice_handler(
                [&](std::size_t index) { (void)live_event->choose(*runner, index); });
        }
        if ((family_play || opt.event || !opt.ui_scene.empty()) && ui != nullptr) {
            // The important event (UI-D07): a PLACEHOLDER event of the mockup until the event engine (E11) delivers
            // them. Modal; the game is paused while it is open (the autopause) and resumes at the choice.
            auto event_result = pat::ui::EventWindow::create(
                *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "event.rml",
                std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR), ui_loc);
            if (event_result) {
                event_window = std::move(event_result).value();
                pat::ui::TimeBar* tb = time_bar.get();
                int* before = &speed_before_event;
                event_window->set_event_shown_handler([tb, &runner, before](const pat::ui::EventView& shown) {
                    if (shown.autopause && tb && runner && runner->speed() != pat::sim::Speed::Paused) {
                        *before = runner->speed() == pat::sim::Speed::Unlimited ? 5 : static_cast<int>(runner->speed());
                        tb->press_speed(0);
                    }
                });
                event_window->set_close_on_choice(!family_play);
                event_window->set_choice_handler([&, tb, before](std::size_t index) {
                    if (family_play) {
                        ui->set_activation_feedback(std::nullopt);
                        if (!decision || decision_sent || index >= decision->commands.size()) {
                            return;
                        }
                        auto& choice = decision->commands[index];
                        if (decision->story && (!choice || !story_pause || story_pause->choice_tick)) {
                            return;  // A disabled or already submitted option cannot dismiss a story.
                        }
                        const bool inspect = !choice && decision->beat == pat::spike::SuccessionBeat::Council;
                        if (choice) {
                            (void)submit_decision(*choice);
                            return;
                        }
                        event_window->close();
                        decision.reset();
                        if (inspect && !quit_after_decision) {
                            show_family({});
                            play_interface_sound(UiContext::Activation::Paper);
                        }
                    }
                    if (*before != 0 && tb != nullptr) {
                        tb->press_speed(*before);
                    }
                    *before = 0;
                });
                if (opt.event) {  // a teaser scene opens it by its script
                    event_window->show_event(pat::ui::make_placeholder_event(ui_loc));
                }
            } else {
                if (family_play) {
                    PAT_LOG_ERROR("spike", "family event window: {}", event_result.error().message);
                    return 1;
                }
                PAT_LOG_WARN("spike", "event window: {}", event_result.error().message);
            }
        }
        // In a running session the start menu also hosts settings and the restore progress screen.
        const bool playable = runner && !live_event && !capturing && !opt.bench &&
                              ((!desc.hidden && opt.shot_file.empty()) || opt.pause_save_smoke);
        if (opt.menu != 0 || playable) {
            auto menu_result = pat::ui::MenuWindow::create(*ui,
                                                           std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "menu.rml",
                                                           std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                           ui_loc);
            if (menu_result) {
                menu = std::move(menu_result).value();
                const auto directory = opt.menu == 1 && opt.menu_screen != "overview" && !opt.user_dir.empty()
                                           ? opt.user_dir / "saves"
                                           : std::filesystem::path{};
                menu_restore = std::make_unique<pat::game::MenuRestore>(directory, session, world_provinces, reload_m1);
                menu->set_snapshot(pat::game::menu_snapshot_from_catalog(menu_restore->entries(), ui_loc));
                if (campaign) {
                    pat::game::StartOptions start_options;
                    start_options.data_root = opt.data_root;
                    start_options.localizer = &ui_loc;
                    start_options.loaded_map = {&map, map_keys};
                    start_options.expected_replay_id = session.replay_id;
                    if (!directory.empty()) {
                        start_options.save_dir = directory;
                    }
                    menu_campaign = std::make_unique<pat::game::MenuCampaign>(std::move(start_options), kSimulationSeed);
                    menu->set_new_game(pat::game::menu_new_game_from_scenario(
                        *preview->definition, *world_snapshot, ui_loc));
                } else {
                    menu->set_new_game(succession ? pat::game::succession_menu(ui_loc, *world_snapshot)
                                                  : pat::ui::make_placeholder_new_game(ui_loc));
                }
                pat::ui::SettingsModel settings = settings_file.model;  // the saved values (or the defaults)
                settings.ui_scale = static_cast<int>(std::lround(opt.user_ui_scale * 100.0f));
                menu->set_settings(settings);
                pat::ui::MenuActions actions;
                if (menu_campaign) {
                    actions.validate_custom = [&](const pat::ui::MenuCustomHouse& founder) {
                        return pat::game::custom_house_error(founder, preview->session, ui_loc);
                    };
                    actions.start_game = [&](const pat::ui::MenuStart& start) {
                        prepared_save.reset();
                        prepared_session.reset();
                        menu_campaign->request(start);
                    };
                } else {
                    // The non-playable menu previews exercise just the boards.
                    actions.start_game = [&menu_prepare](const pat::ui::MenuStart&) { menu_prepare = 0.0f; };
                }
                actions.continue_game = [&menu_restore] { menu_restore->request(); };
                actions.load_save = [&menu_restore](const std::string& id) { menu_restore->request(id); };
                actions.cancel_prepare = [&] {
                    menu_prepare = -1.0f;
                    menu_restore->cancel();
                    if (menu_campaign) {
                        menu_campaign->cancel();
                    }
                    prepared_session.reset();
                    prepared_save.reset();
                };
                actions.enter_game = [&] {
                    if (decision_sent) {
                        return;
                    }
                    if (prepared_save) {
                        auto& loaded = *prepared_save->simulation;
                        if (succession) {
                            auto exact = pat::content::SessionContent::for_succession_scenario(
                                loaded.world().game().setup.scenario_key);
                            if (!exact) {
                                PAT_LOG_ERROR("spike", "unexpected scenario in a prepared succession game");
                                return;
                            }
                            session = std::move(*exact);
                        } else if (campaign) {
                            if (prepared_session) {
                                session = std::move(*prepared_session);
                            } else if (const auto previous_campaign = preview->session.previous_campaign_for(
                                           loaded.world().economy().meta.rules_hash)) {
                                session = *previous_campaign;
                            } else {
                                session = preview->session;
                            }
                            prepared_session.reset();
                        }
                        if (marriage) {
                            marriage->reset(&marriage_rules());
                        }
                        speed_before_marriage = pat::sim::Speed::Paused;
                        if (council) {
                            council->reset();
                        }
                        if (relations) {
                            relations->reset();
                        }
                        if (feud_toasts) {
                            feud_toasts->reset();
                        }
                        if (journal) {
                            journal->reset();
                        }
                        speed_before_review = pat::sim::Speed::Paused;
                        review_from_character = {};
                        council_decision_applied = false;
                        deferred_resume_speed.reset();
                        if (pause_session) {
                            pause_session->restored();
                        }
                        if (runner) {
                            if (dev_events) {
                                // A dispatcher must be registered before tick one. Reconcile with the latest
                                // hot-reloaded event set only in developer mode, keeping pending commands.
                                auto dev_session = pat::content::assemble_session(session, pat::sim::World(pat::sim::Date{}, 0));
                                install_dev_events(dev_session);
                                const auto pending = loaded.pending_internal();
                                dev_session.restore_state(loaded.world(), {pending.begin(), pending.end()});
                                loaded = std::move(dev_session);
                            }
                            auto next = make_scenario_runner(std::move(loaded));
                            runner->stop();
                            runner = std::move(next);
                            runner->start();  // paused at the exact saved date
                            world_snapshot = runner->latest_snapshot();
                        } else {
                            world_snapshot = loaded.snapshot();  // --no-sim
                        }
                        prepared_save.reset();
                        (void)reset_campaign_sheet();
                        if (summary) {
                            // A loaded terminal save still needs a way out. A continued sandbox has
                            // already presented its deadline, even when it retained an earlier win.
                            summary->show(false);
                            last_result = pat::sim::game::GameStatus::None;
                            last_result_flags = world_snapshot->game().setup.flags;
                        }
                        // Different runners can publish the same version and the same province owners.
                        seen_version = ~static_cast<std::uint64_t>(0);
                        last_owner_palette.clear();
                        province_dirty = true;
                        shown_character = {};
                        family_root = {};
                        book_dynasty = {};
                        if (house_book) {
                            house_book->hide();
                            house_book->clear_conflicts();
                            house_book->set_snapshot({});
                        }
                        if (family) {
                            family->show(false);
                            family->set_snapshot({});
                        }
                        character_refresh = 1.0e9f;
                        speed_before_event = 0;
                        if (family_play) {
                            last_council_day = world_snapshot->today().days() -
                                               world_snapshot->game().setup.start_date.days();
                            story_pause.reset();
                            decision.reset();
                            quit_after_decision = false;
                            event_window->close();
                            agenda_open = false;
                            refresh_agenda();
                            update_affairs();
                            family_version = ~std::uint64_t{0};
                            character_visible = false;
                            character->show(false);
                            character->clear_relations();
                            character->set_snapshot({});
                            hud->set_active_nav({});
                            if (tooltips) {
                                tooltips->close_all();
                            }
                            selected = 0;
                            province_open = false;
                            if (province) {
                                province->show(false);
                            }
                            if (family_default_view) {
                                // The angled menu backdrop ends here. Start a fresh geographic
                                // session north-up and leave subsequent turns to the player.
                                if (interactive_camera && complete_geo_map) {
                                    camera.set_yaw(0.0f);
                                }
                                const auto owned =
                                    world_snapshot->provinces_of(pat::game::viewpoint_dynasty(*world_snapshot));
                                if (!owned.empty()) {
                                    focus_province(owned.front());
                                }
                            }
                        }
                    }
                    menu->close();
                };
                if (succession) {
                    actions.start_scenario = [&, enter = actions.enter_game](const pat::ui::MenuStart& start) {
                        const auto* house = pat::content::succession_house(start.house_id);
                        if (!house) {
                            return;
                        }
                        prepared_save = std::make_unique<pat::game::LoadResult>();
                        prepared_save->simulation.emplace(pat::content::assemble_session(
                            pat::content::SessionContent::succession_v3(),
                            pat::content::make_succession_v3_scenario(kSimulationSeed, house->dynasty)));
                        camera.set_focus(geometry.width * opt.view_fx, geometry.height * opt.view_fy);
                        camera.set_distance(opt.view_dist);
                        camera.set_yaw(opt.view_yaw);
                        enter();
                        last_council_day = -1;
                    };
                }
                // Settings are persisted together so future consumers receive their saved values as well.
                actions.apply_settings = [&](const pat::ui::SettingsModel& settings) {
                    PAT_LOG_INFO("spike",
                                 "menu: apply settings, UI scale {}%, map quality {}, shadows {}",
                                 settings.ui_scale,
                                 settings.map_quality,
                                 settings.shadows);
                    if (opt.quality < 0) {
                        map_quality_index = settings.map_quality;
                    }
                    if (opt.shadow_level < 0) {
                        shadow_level = settings.shadows;
                    }
                    settings_file.model = settings;
                    if (tooltips) {
                        tooltips->close_all();
                    }
                    if (!settings_path.empty()) {
                        if (auto saved = pat::ui::save_settings(settings_path, settings_file); !saved) {
                            PAT_LOG_WARN("spike", "settings.pd was not written");
                        }
                    }
                    opt.user_ui_scale = static_cast<float>(settings.ui_scale) / 100.0f;
                    ui_scale = design_ui_scale(renderer->size(), opt.user_ui_scale);
                    if (ui) {
                        ui->resize(renderer->size(), ui_scale);
                    }
                };
                actions.quit = [&] {
                    if (menu_music && menu_music->playing()) {
                        menu->close();
                        menu_quit_deadline_ns = now_ns() + 1'000'000'000LL;
                    } else {
                        running = false;
                    }
                };
                actions.open_url = [](const std::string& url) {
                    if (!SDL_OpenURL(url.c_str())) {
                        PAT_LOG_WARN("spike", "could not open {}: {}", url, SDL_GetError());
                    }
                };
                menu->set_actions(std::move(actions));
                if (opt.menu != 0) {
                    open_menu_screen(*menu, opt.menu == 3 ? "overview" : opt.menu_screen);
                }
                if (playable) {
                    auto pause = pat::ui::PauseMenu::create(*ui,
                                                           std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "pause_menu.rml",
                                                           std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR),
                                                           ui_loc);
                    if (pause) {
                        const auto saves = opt.user_dir.empty() ? std::filesystem::path{} : opt.user_dir / "saves";
                        pause_session = std::make_unique<pat::spike::PauseSession>(
                            std::move(pause).value(), *menu, *menu_restore, runner, saves, ui_loc,
                            named_registry, [&running] { running = false; }, campaign_definition);
                        pause_session->set_pause_handler([&](bool paused) {
                            play_interface_sound(paused ? UiContext::Activation::Pause : UiContext::Activation::Resume);
                        });
                        if (hud) {
                            hud->set_nav_available("system", true);
                        }
                    } else {
                        PAT_LOG_ERROR("spike", "pause menu: {}", pause.error().message);
                    }
                }
                if (!desc.hidden && !capturing && opt.shot_file.empty() && opt.bench == 0) {
                    auto music = MenuMusic::create(
                        MenuMusic::Assets{
                            std::filesystem::path(PATRIARCH_SPIKE_MUSIC_DIR) / "before-the-council.opus",
                            std::filesystem::path(PATRIARCH_SPIKE_MUSIC_DIR) / "beyond-the-river.opus",
                            std::filesystem::path(PATRIARCH_SPIKE_MUSIC_DIR).parent_path() / "sfx"},
                        menu_music_volume(settings));
                    if (music) {
                        menu_music = std::move(music).value();
                    } else {
                        PAT_LOG_WARN("spike", "audio: {}", music.error().message);
                    }
                }
            } else {
                PAT_LOG_WARN("spike", "menu: {}", menu_result.error().message);
            }
        }
    }

    if (family_play) {
        if (!menu || !time_bar || !character || !family || !pause_session || !event_window || !hud || !agenda) {
            PAT_LOG_ERROR("spike", "missing a required family interface");
            return 1;
        }
        auto inbox = pat::ui::JournalWindow::create(
            *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "journal.rml", PATRIARCH_SPIKE_ICONS_DIR, ui_loc);
        if (!inbox) {
            PAT_LOG_ERROR("spike", "journal: {}", inbox.error().message);
            return 1;
        }
        journal = std::make_unique<pat::spike::JournalSession>(
            std::move(inbox).value(), ui_loc, settings_file.model, campaign_definition,
            pat::spike::JournalSession::Hooks{
                [&] { return runner->latest_snapshot(); },
                [&] { return family_events.get(); },
                [&] { return runner->installed_rules(); },
                [&] {
                    if (!begin_campaign_sheet(true))
                        return false;
                    hud->set_active_nav("chronicle");
                    return true;
                },
                leave_goals,
                [&](std::uint32_t instance) {
                    if (!before_campaign_sheet || decision_sent || decision || story_pause)
                        return false;
                    adopt_world(runner->latest_snapshot());
                    if (!show_story(*before_campaign_sheet, false, instance))
                        return false;
                    before_campaign_sheet.reset();
                    hud->set_active_nav({});
                    return true;
                },
                submit_decision,
                [&](const pat::ui::JournalPreferences& selected_settings) {
                    auto file = settings_file;
                    file.model = menu->settings();
                    file.model.notifications = selected_settings.channels;
                    file.model.pause_on_events = selected_settings.pause;
                    file.model.tooltips = selected_settings.hints;
                    if (!settings_path.empty() && !pat::ui::save_settings(settings_path, file))
                        return false;
                    settings_file = std::move(file);
                    menu->set_settings(settings_file.model);
                    if (tooltips)
                        tooltips->close_all();
                    return true;
                }});
        if (house_book)
            house_book->set_journal_handler(open_player_journal);
        if (campaign) {
            auto goal_result = pat::ui::GoalWindow::create(
                *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "goals.rml", PATRIARCH_SPIKE_ICONS_DIR, ui_loc);
            if (!goal_result) {
                PAT_LOG_ERROR("spike", "campaign goals: {}", goal_result.error().message);
                return 1;
            }
            goals = std::move(goal_result).value();
            auto court_result = CourtWindows::create(
                *ui, PATRIARCH_SPIKE_UI_DIR, PATRIARCH_SPIKE_ICONS_DIR, ui_loc,
                {court_context, [&] { return runner->latest_snapshot(); }, submit_decision, leave_campaign_sheet,
                 open_player_journal,
                 [&] {
                     if (!runner || !before_campaign_sheet || runner->speed() != pat::sim::Speed::Paused ||
                         decision_sent || decision || story_pause || summary_due() || !world_snapshot ||
                         !world_snapshot->event_state().queue.empty() ||
                         pat::sim::events::autopause_pending(*world_snapshot))
                         return false;
                     runner->step(1);
                     return true;
                 }});
            if (!court_result) {
                PAT_LOG_ERROR("spike", "court: {}", court_result.error().message);
                return 1;
            }
            court_windows = std::move(court_result).value();
            auto army_result = pat::spike::ArmyWindows::create(
                *ui, PATRIARCH_SPIKE_UI_DIR, ui_loc,
                {army_context, [&] { return runner->latest_snapshot(); },
                 [&] { return runner->request_checkpoint(pat::sim::CheckpointKind::OrderReview); },
                 submit_decision,
                 [&](bool paused) {
                     leave_campaign_sheet(paused ? CourtWindows::Exit::StayPaused : CourtWindows::Exit::RestoreSpeed);
                 },
                 map.province_list.size(), map_to_world, focus_province,
                 std::filesystem::path(PATRIARCH_SPIKE_ICONS_DIR).parent_path() / "art"});
            if (!army_result) {
                PAT_LOG_ERROR("spike", "army: {}", army_result.error().message);
                return 1;
            }
            army_windows = std::move(army_result).value();
            auto treasury_result = pat::spike::TreasuryWindows::create(
                *ui, PATRIARCH_SPIKE_UI_DIR, ui_loc,
                {preview_treasury, [&] { return runner->latest_snapshot(); },
                 [&] { return runner->request_checkpoint(pat::sim::CheckpointKind::OrderReview); },
                 submit_decision, [&] { leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed); }});
            if (!treasury_result) {
                PAT_LOG_ERROR("spike", "treasury: {}", treasury_result.error().message);
                return 1;
            }
            treasury_windows = std::move(treasury_result).value();
            hud->set_treasury_handler([&] { open_treasury({}); });
            if (province) {
                province->set_manage_handler([&] {
                    const auto estate = selected_estate();
                    if (province_open && estate.valid())
                        open_treasury({pat::ui::TreasuryPage::Projects, estate.value()});
                });
            }
            hud->set_founder_search_handler([&](std::uint32_t member) {
                if (!runner || before_campaign_sheet || decision_sent || decision || story_pause ||
                    reviewing_order() || (marriage && marriage->visible()) || menu->visible() ||
                    pause_session->active() || (summary && summary->visible())) {
                    return;
                }
                // A death or a reply can arrive between painting the HUD and clicking it.
                adopt_world(runner->latest_snapshot());
                if (!world_snapshot || summary_due())
                    return;
                const auto founder = pat::game::solitary_founder(*world_snapshot);
                if (founder.valid() && founder.value() == member &&
                    pat::game::can_search_marriage(*world_snapshot, marriage_rules(), founder)) {
                    (void)open_marriage(pat::ui::FamilyId(member), MarriageWindows::Page::Character);
                }
            });
            hud->set_goals_handler([&] {
                if (begin_campaign_sheet()) {
                    refresh_goals();
                    goals->show(true);
                }
            });
            goals->set_close_handler(leave_goals);
            goals->set_change_handler([&](std::uint8_t slot, const std::string& id) {
                if (decision_sent || !goals->visible() || !goals_world || goals_world != runner->latest_snapshot()) {
                    return false;
                }
                const auto order = pat::game::campaign_goal_order(*goals_world, session.game_rules, slot, id);
                return order && submit_decision(*order, [&](const pat::sim::RunnerDecision& result) {
                    if (goals->visible()) {
                        refresh_goals();
                        if (!result.world || result.outcome != pat::sim::Rejection::None) {
                            goals->change_rejected();
                        }
                    } else {
                        leave_goals();
                    }
                });
            });
            auto result = pat::ui::SummaryWindow::create(
                *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "summary.rml", PATRIARCH_SPIKE_ICONS_DIR, ui_loc);
            if (!result) {
                PAT_LOG_ERROR("spike", "campaign summary: {}", result.error().message);
                return 1;
            }
            summary = std::move(result).value();
            summary->set_action_handler([&](pat::ui::SummaryAction action) {
                if (decision_sent || !world_snapshot || !summary->visible()) {
                    return;
                }
                if (action == pat::ui::SummaryAction::Sandbox) {
                    namespace gm = pat::sim::game;
                    if (gm::game_status(*world_snapshot) == gm::GameStatus::Sandbox) {
                        summary->show(false);
                        return;
                    }
                    const pat::sim::Command order{
                        gm::player_dynasty(*world_snapshot), pat::sim::cmd::ChangeGoal{gm::kPrimarySlot, gm::Goal::Sandbox}};
                    (void)submit_decision(order, [&](const pat::sim::RunnerDecision& answer) {
                        if (answer.world && answer.outcome == pat::sim::Rejection::None) {
                            summary->show(false);
                        }
                    });
                    return;
                }
                summary->show(false);
                menu_restore->refresh(opt.user_dir.empty() ? std::filesystem::path{} : opt.user_dir / "saves");
                menu->set_snapshot(pat::game::menu_snapshot_from_catalog(menu_restore->entries(), ui_loc));
                // Start a fresh selection after a completed campaign. A failed preparation,
                // in contrast, stays on the form with all player input intact.
                menu->set_new_game(menu->new_game());
                menu->open();
                if (action == pat::ui::SummaryAction::NewGame) {
                    menu->press_item("new");
                }
            });
        }
        auto windows = MarriageWindows::create(*ui, PATRIARCH_SPIKE_UI_DIR, PATRIARCH_SPIKE_ICONS_DIR,
                                               ui_loc, marriage_rules(), submit_decision, return_from_marriage,
                                               campaign_definition);
        if (!windows) {
            PAT_LOG_ERROR("spike", "marriage windows: {}", windows.error().message);
            return 1;
        }
        marriage = std::move(windows).value();
        if (runner && house_book) {
            auto review = pat::ui::CouncilReviewWindow::create(
                *ui, std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "council_review.rml",
                PATRIARCH_SPIKE_ICONS_DIR, ui_loc);
            if (!review) {
                PAT_LOG_ERROR("spike", "succession review: {}", review.error().message);
                return 1;
            }
            const auto latest = [&] { return runner->latest_snapshot(); };
            const auto checkpoint = [&] {
                return runner->request_checkpoint(pat::sim::CheckpointKind::OrderReview);
            };
            council = std::make_unique<pat::spike::CouncilDialog>(
                std::move(review).value(), ui_loc, session.succession, latest, checkpoint,
                submit_decision, [&](bool applied) { return_from_review(applied, false); });
            house_book->set_review_handler([&] { review_council(book_dynasty, {}); });

            const std::filesystem::path assets(PATRIARCH_SPIKE_UI_DIR);
            auto settle = pat::ui::RelationReviewWindow::create(
                *ui, assets / "relation_review.rml", PATRIARCH_SPIKE_ICONS_DIR, ui_loc);
            if (!settle) {
                PAT_LOG_ERROR("spike", "relations review: {}", settle.error().message);
                return 1;
            }
            relations = std::make_unique<pat::spike::RelationDialog>(
                std::move(settle).value(), ui_loc, [&] { return runner->installed_rules(); },
                latest, checkpoint, submit_decision, [&] { return_from_review(false, true); });
            relations->connect(*character, *house_book,
                               [&](pat::ui::FamilyId a, pat::ui::FamilyId b, bool from_book) {
                                   review_order(from_book ? pat::ui::FamilyId{} : a,
                                                [&] { return relations->open(a, b); });
                               });

            auto messages = pat::ui::FeudWindow::create(*ui, assets / "feud_window.rml", ui_loc);
            if (!messages) {
                PAT_LOG_ERROR("spike", "conflict notices: {}", messages.error().message);
                return 1;
            }
            feud_toasts = std::make_unique<pat::spike::FeudToasts>(std::move(messages).value());
        }
    }

    // Sun by the clock (phase P5): fixed with --time, cycling with --day-seconds or the N key.
    bool sun_by_time = opt.time_hour >= 0.0f || opt.day_seconds > 0.0f;
    float solar_hour = opt.time_hour >= 0.0f ? opt.time_hour : 9.0f;
    float day_seconds = opt.day_seconds;
    int day_of_year = 172;  // follows the simulation date when there is one
    float cursor_x = -1.0f;
    float cursor_y = -1.0f;
    bool left_down = false;
    bool right_down = false;
    float press_x = 0.0f;
    float press_y = 0.0f;
    bool dragged = false;
    std::uint16_t hovered = 0;
    bool key_w = false, key_a = false, key_s = false, key_d = false, key_q = false, key_e = false;

    // ---- teaser scenes (docs/dev/capture-howto.md section 7): the windows the scripts may open, and what they do
    std::unique_ptr<pat::spike::TeaserDirector> teaser;
    if (ui && !opt.ui_scene.empty()) {
        const std::filesystem::path ui_dir = PATRIARCH_SPIKE_UI_DIR;
        teaser = std::make_unique<pat::spike::TeaserDirector>(*ui, ui_dir / "teaser_cursor.rml");
        for (const auto& task : capture_tasks) {
            if (task.scene) {
                teaser->add_politics(task.scene->script, ui_dir, ui_loc);
            }
        }
        using pat::spike::TeaserDirector;
        const auto show_document = [](Rml::ElementDocument* doc, bool open) {
            if (doc != nullptr) {
                if (open) {
                    doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
                } else {
                    doc->Hide();
                }
            }
        };
        if (hud) {
            teaser->add_window("hud", {[&] { return hud->document(); }, [&](bool open, const std::string&) { hud->show(open); }});
        }
        if (time_bar) {
            teaser->add_window("time", {[&] { return time_bar->document(); },
                                        [&, show_document](bool open, const std::string&) {
                                            show_document(time_bar->document(), open);
                                        }});
        }
        if (agenda) {
            teaser->add_window("agenda", {[&] { return agenda->document(); }, [&](bool open, const std::string&) { agenda->show(open); }});
        }
        if (overlays) {
            teaser->add_window("overlays", {[&] { return overlays->document(); }, [&](bool open, const std::string&) { overlays->show(open); }});
        }
        if (province) {
            teaser->add_window("province", {[&] { return province->document(); },
                                            [&](bool open, const std::string&) {
                                                province_open = open;
                                                province_dirty = true;
                                                province->show(open);
                                            }});
        }
        if (family) {
            teaser->add_window("family_tree", {[&] { return family->document(); },
                [&](bool open, const std::string&) {
                    if (open) {
                        const auto world = pat::content::make_dynasty_scenario(kSimulationSeed);
                        const auto head = world.dynasties().head[2];  // Dolgorukov in dynasty.v1
                        auto tree = pat::game::family_tree_snapshot(
                            ui_loc, world, head, &marriage_rules(), &session.succession);
                        if (opt.lang == "en") {
                            tree.house = "House " + pat::spike::teaser_latin_house(tree.house);
                            for (auto& person : tree.people) {
                                person.name = pat::spike::teaser_latin(person.name);
                                person.full_name = pat::spike::teaser_latin(person.full_name);
                            }
                        }
                        family->set_snapshot(tree);
                        family->focus(tree.head);
                    }
                    family->show(open);
                }});
        }
        if (character) {
            character->set_snapshot(pat::spike::make_teaser_character(ui_loc));
            teaser->add_window("character", {[&] { return character->document(); },
                                             [&](bool open, const std::string& variant) {
                                                 character_visible = open;
                                                 if (open && !variant.empty()) {
                                                     character->set_tab(variant);
                                                 }
                                                 character->show(open);
                                             }});
        }
        if (event_window) {
            event_window->set_close_on_choice(false);  // the scene fades the window out itself after the click
            teaser->add_window("event", {[&] { return event_window->document(); },
                                         [&](bool open, const std::string&) {
                                             if (open) {
                                                 event_window->show_event(pat::ui::make_placeholder_event(ui_loc));
                                             } else {
                                                 event_window->close();
                                             }
                                         }});
        }
#ifdef PAT_SPIKE_HAS_COURT_DIALOGS
        if (!court_windows) {
            auto court_result = pat::ui::CourtDialogs::create(*ui, ui_dir / "court_dialogs.rml", ui_loc);
            if (court_result) {
                court_dialogs = std::move(court_result).value();
                // The real flow of the window: "send" is answered with the "sent" sheet (the host does it in the game).
                court_dialogs->set_gift_handler([&court_dialogs](std::int64_t) { court_dialogs->show_gift_sent(); });
                teaser->add_window("court", {[&] { return court_dialogs->document(); },
                                             [&](bool open, const std::string& variant) {
                                                 if (!open) {
                                                     court_dialogs->close();
                                                 } else if (variant == "sent") {
                                                     court_dialogs->show_gift_sent();
                                                 } else if (variant == "petition") {
                                                     court_dialogs->show_petition(teaser_petition());
                                                 } else {
                                                     court_dialogs->show_gift(teaser_gift());
                                                 }
                                             }});
            } else {
                PAT_LOG_WARN("spike", "court dialogs: {}", court_result.error().message);
            }
        }
#endif
        TeaserDirector::SceneHooks hooks;
        hooks.count = [&](std::string_view resource, std::int64_t value) {
            if (!hud) {
                return;
            }
            pat::ui::HudSnapshot shown = hud->snapshot();
            for (pat::ui::HudResource& r : shown.resources) {
                if (r.key == resource) {
                    r.value = value;
                }
            }
            hud->set_snapshot(shown);
        };
        hooks.date = [&](const pat::content::UiDate& start, std::int32_t days) {
            if (time_bar) {
                time_bar->set_date(pat::game::format_date(
                    ui_loc, pat::sim::Date::from_ymd(start.year, start.month, start.day) + days));
                time_bar->set_speed(2);  // the date is running: the bar shows a speed, not the pause
            }
        };
        hooks.select = [&](std::int32_t id, const std::string& key) {
            if (!key.empty()) {
                // A province named by its key (ru_moskva): keys[i] of the map belongs to province i + 1.
                id = 0;
                for (std::size_t i = 0; i < map_keys.size(); ++i) {
                    if (map_keys[i] == key || pat::mapdata::province_content_id(map_keys[i]) == key) {
                        id = static_cast<std::int32_t>(i + 1);
                        break;
                    }
                }
                if (id == 0) {
                    PAT_LOG_WARN("spike", "teaser: no province with the key '{}' on this map", key);
                }
            }
            selected = id > 0 ? interactive(static_cast<std::uint16_t>(id)) : 0;
            province_dirty = true;
        };
        teaser->set_hooks(std::move(hooks));
    }

    // ---- capture mode (E5-A14): the look of a preset on top of the command line, and the position in the work
    const bool base_date_set = opt.date_set;
    const pat::sim::Date base_date = opt.date_override;
    const int base_lighting = opt.lighting_mode;
    const bool base_sun_by_time = sun_by_time;
    const float base_solar_hour = solar_hour;
    const std::uint16_t base_selected = selected;
    const bool base_labels_on = labels_on;
    const bool base_borders = opt.style.borders;
    std::optional<float> preset_haze;
    std::optional<float> preset_dof;
    const auto apply_look = [&](const pat::content::CapturePreset& preset) {
        using pat::content::CaptureLighting;
        const auto date = pat::game::capture_season_date(
            preset, base_date_set ? std::optional(base_date) : std::nullopt, opt.capture_style_winter);
        opt.date_set = date.has_value();
        opt.date_override = date.value_or(base_date);
        opt.lighting_mode = preset.lighting == CaptureLighting::Golden    ? 2
                            : preset.lighting == CaptureLighting::Default ? 1
                                                                          : base_lighting;
        preset_haze = preset.haze;
        preset_dof = preset.capture_dof;
        sun_by_time = preset.time_hour.has_value() || base_sun_by_time;
        solar_hour = preset.time_hour.value_or(base_solar_hour);
        view->set_mode(static_cast<MapMode>(preset.mode));
        selected = preset.select != 0 ? interactive(static_cast<std::uint16_t>(std::clamp(preset.select, 0, 65535)))
                                      : base_selected;
        labels_on = preset.labels.value_or(base_labels_on);
        opt.style.borders = preset.borders.value_or(base_borders);
    };
    std::size_t capture_index = 0;       // the task being served
    std::int32_t capture_frame = 0;      // its frame
    int capture_pass = 0;                // draws of this frame so far (warm-up and settling draws are not saved)
    bool capture_task_started = false;
    std::optional<Vec3> scenery_eye;
    int capture_saved = 0;
    int capture_failed = 0;
    int capture_sub = 0;                // sub-frame of the current frame (--subframes)
    std::vector<float> capture_ground;  // smoothed ground height under the target, per frame of a flight
    std::FILE* capture_log_file = nullptr;
    float capture_day_frac = 0.0f;  // fraction of a day between the season date and the next day
    // Temporal supersampling of a teaser frame: the samples of one frame are summed here, then averaged.
    std::vector<std::uint32_t> capture_accum;
    const auto add_capture_sample = [&capture_accum](const std::vector<std::uint8_t>& rgba, bool first) {
        if (first || capture_accum.size() != rgba.size()) {
            capture_accum.assign(rgba.size(), 0u);
        }
        for (std::size_t i = 0; i < rgba.size(); ++i) {
            capture_accum[i] += rgba[i];
        }
    };

    std::optional<pat::data::DirectorySource> reload_source;
    std::optional<pat::content::M1HotReload> hot_reload;
    std::optional<std::string> reload_error;
    std::int64_t next_reload_poll_ns = 0;
    if (reload_m1) {
        reload_source.emplace(opt.data_root);
        hot_reload.emplace(*reload_source, map, map_keys);
        hot_reload->subscribe([&](pat::content::M1HotReload::Snapshot next,
                                  const pat::data::ContentSource& validated_source) {
            if (runner && next->event_set && runner->request_event_reload(next->event_set)) {
                dev_events = next->event_set;
            }
            const bool names_changed = !std::ranges::equal(m1_province_names(), next->province_names);
            presentation = std::move(next);
            // Texts and events were validated against the same captured bytes.
            auto texts = pat::loc::load_localization(validated_source);
            if (texts.ok()) {
                ui_loc = std::move(texts.localizer);
            }
            if (hud) {
                hud->relocalize();
            }
            if (agenda) {
                agenda->relocalize();
            }
            if (overlays) {
                overlays->relocalize();
            }
            if (time_bar) {
                time_bar->relocalize();
            }
            if (character) {
                character->relocalize();
            }
            if (province) {
                province->relocalize();
                province_dirty = true;
            }
            if (credits) {
                pat::content::CreditsResult reloaded_credits =
                    pat::content::load_credits_content(validated_source);
                if (reloaded_credits) {
                    credits_list = std::move(reloaded_credits).value();
                }
                credits->relocalize();
                credits->set_snapshot(pat::game::credits_snapshot(ui_loc, credits_list));
            }
            seen_version = ~static_cast<std::uint64_t>(0);  // writes the date again
            if (labels && names_changed) {
                labels->replace_labels(historical_label_set(labels->atlas()));
            }
        });
    }

    // Benchmark bookkeeping.
    std::vector<double> frame_ms;
    std::vector<double> gpu_ms;
    // Per-frame UI phase times (bench only): scroll + list window rebuild, RmlUi update, RmlUi render.
    std::vector<double> ui_rows_ms;
    std::vector<double> ui_update_ms;
    std::vector<double> ui_render_ms;
    std::size_t min_nodes = ~static_cast<std::size_t>(0);
    std::size_t max_nodes = 0;
    std::size_t min_trees = ~static_cast<std::size_t>(0);  // E5-A8
    std::size_t max_trees = 0;
    std::size_t max_buildings = 0;  // E5-A11
    std::size_t max_forest_tiles = 0;
    double max_mode_switch_ms = 0.0;
    std::int64_t bench_frame = 0;

    const auto refresh_ai = [&] {
        if (!ai_window || !runner || decision_sent || !ai_window->visible())
            return;
        const auto snapshot = runner->latest_snapshot();
        if (!snapshot || snapshot == ai_world)
            return;
        const auto names = campaign ? campaign_names(*snapshot) : pat::game::CampaignViewNames{};
        const auto view = pat::game::build_ai_view(opt.dev, ui_loc, *snapshot, runner->installed_rules(),
                                                  ai_house, names);
        if (view) {
            ai_house = view->selected ? std::optional{view->selected->house} : std::nullopt;
            ai_window->update(*view);
            ai_world = snapshot;
        }
    };
    const auto close_ai = [&] {
        ai_world.reset();
        ai_house.reset();
        pending_ai_close = campaign && decision_sent.has_value();
        if (campaign && !pending_ai_close)
            leave_campaign_sheet(CourtWindows::Exit::RestoreSpeed);
    };
    if (opt.dev && ui && runner) {
        const auto path = std::filesystem::path(PATRIARCH_SPIKE_UI_DIR) / "ai_window.rml";
        auto opened = pat::ui::AiWindow::create(*ui, path, ui_loc, opt.dev);
        if (!opened) {
            PAT_LOG_ERROR("spike", "{}", opened.error().message);
            return 1;
        }
        ai_window = std::move(opened).value();
        ai_window->set_close_handler(close_ai);
        ai_window->set_select_handler([&](std::uint32_t house) {
            ai_house = house;
            ai_world.reset();
            refresh_ai();
        });
        ai_window->set_submit_handler([&](const pat::ui::AiRequest& edit) {
            if (!runner || decision_sent || !ai_window->visible() || ai_house != edit.house)
                return false;
            const auto snapshot = runner->latest_snapshot();
            if (!snapshot)
                return false;
            const auto command = pat::game::ai_edit(opt.dev, *snapshot, runner->installed_rules(), edit);
            return command && submit_decision(*command);
        });
    }

    Rml::ElementDocument* dev_console = nullptr;
    Rml::ElementFormControlInput* dev_input = nullptr;
    std::string dev_result = "Enter a command; events_stats, dump_queue, dump_chains, dump_scope realm:0";
    std::string dev_displayed;
    if (opt.dev && ui && runner && dev_events) {
        dev_console = ui->context()->LoadDocumentFromMemory(R"(<rml><head><style>
body { position: absolute; right: 12dp; top: 70dp; width: 460dp; padding: 10dp; background-color: #20252cf0; color: #eee; font-family: "PT Sans Caption"; font-size: 13dp; }
input { width: 440dp; height: 24dp; background-color: #444; color: #fff; }
#dev-result { max-height: 220dp; overflow-y: auto; white-space: pre; }
</style></head><body><div>DEV — commands apply on the next tick (Enter)</div><input id="dev-input" type="text"/><div id="dev-result"/></body></rml>)");
        if (dev_console) {
            dev_input = static_cast<Rml::ElementFormControlInput*>(dev_console->GetElementById("dev-input"));
            dev_console->Show();
        }
    }
    const std::int64_t live_smoke_deadline = now_ns() + 15'000'000'000LL;
    pat::spike::PauseSmoke pause_smoke;
    if (opt.pause_save_smoke && !pause_session) {
        PAT_LOG_ERROR("spike", "pause save smoke: pause UI unavailable");
        return 1;
    }
    if (opt.menu_restore_smoke) {
        if (!menu || !menu->has_save_variant() || menu->snapshot().placeholder) {
            PAT_LOG_ERROR("spike", "menu restore smoke: no compatible save");
            return 1;
        }
        menu->press_item("continue");
    }
    if (launch.cancelled()) {
        return 0;
    }
    launch.set_stage(pat::spike::LaunchStage::Menu);
    bool launch_frame_pending = launch.enabled();
    pat::spike::CampaignShortcuts campaign_shortcuts;
    while (running) {
        if (launch.cancelled()) {
            break;
        }
        const std::int64_t frame_start = now_ns();
        if (save_frame_bench && !save_frame_bench->begin_frame(frame_start)) {
            break;
        }
        if (menu_music) {
            const bool visible = menu->visible() && !(pause_session && pause_session->active());
            const auto& volume = menu->visible() ? menu->pending_settings() : menu->settings();
            menu_music->set_volume(menu_music_volume(volume));
            menu_music->set_scene(menu_quit_deadline_ns != 0 ? MenuMusic::Scene::Stopped
                                 : visible ? MenuMusic::Scene::Menu
                                 : runner ? MenuMusic::Scene::Campaign : MenuMusic::Scene::Stopped);
            if (menu_quit_deadline_ns != 0 &&
                (frame_start >= menu_quit_deadline_ns || !menu_music->playing())) {
                break;
            }
        }
        bool reload_status_changed = false;
        if (hot_reload && frame_start >= next_reload_poll_ns) {
            const auto reloaded = hot_reload->poll();
            next_reload_poll_ns = now_ns() + kReloadPollNs;
            if (reloaded) {
                reload_status_changed = reload_error.has_value();
                reload_error.reset();
            } else if (!reload_error || *reload_error != reloaded.error().message) {
                reload_error = reloaded.error().message;
                PAT_LOG_ERROR("spike", "M1 content reload: {}", *reload_error);
                reload_status_changed = true;
            }
        }
        if (dev_console) {
            if (reload_status_changed && reload_error) dev_result = "Reload failed; previous events remain active: " + *reload_error;
            if (dev_displayed != dev_result) {
                dev_console->GetElementById("dev-result")->SetInnerRML(pat::ui::escape_markup(dev_result));
                dev_displayed = dev_result;
            }
        }
        events.clear();
        window.poll_events(events);
        if (opt.pause_save_smoke) {
            pause_smoke.input(events);
        }
        const PixelSize px = offscreen ? renderer->size() : window.pixel_size();
        const float width_px = static_cast<float>(std::max(px.w, 1));
        const float height_px = static_cast<float>(std::max(px.h, 1));
        const float aspect = width_px / height_px;
        camera.set_viewport_aspect(aspect);
        // Capture mode steps by the frame rate of the video, never by the real clock: the same flight gives the same frames.
        const float frame_dt = capturing ? 1.0f / static_cast<float>(opt.capture_fps)
                                         : std::clamp(static_cast<float>(frame_start - last_frame_ns) * 1e-9f, 0.0001f, 0.1f);
        last_frame_ns = frame_start;

        // Ground point under a pixel (or the focus if the ray misses the map).
        const auto ground_at = [&](float sx, float sy, Vec3& point) {
            Vec3 origin;
            Vec3 dir;
            if (!make_pick_ray(camera.view_projection(aspect), sx, sy, width_px, height_px, origin, dir)) {
                return false;
            }
            const auto hit = picker.raycast(origin, dir, camera.far_plane() * 2.0f);
            point = hit.point;
            return hit.hit;
        };

        const auto army_map_active = [&] { return army_windows && army_windows->map_active(); };
        const auto map_modal_open = [&] {
            return (menu && menu->visible()) || (pause_session && pause_session->active()) ||
                   (family && family->visible()) || (house_book && house_book->visible()) ||
                   (marriage && marriage->visible()) || reviewing_order() ||
                   (summary && summary->visible()) || (before_campaign_sheet && !army_map_active()) ||
                   (ai_window && ai_window->visible()) ||
                   (event_window && event_window->visible()) || decision_sent.has_value();
        };

        for (const Event& e : events) {
            if (family_play && (decision || decision_sent) && std::holds_alternative<event::Quit>(e)) {
                quit_after_decision = true;
                continue;
            }
            // Campaign pause is routed before RmlUi; other consumed UI events never reach the map.
            const bool tooltip_was_open = tooltips && tooltips->open_levels() != 0;
            const bool event_was_open = event_window && event_window->visible();
            // A key or click that closed a modal still belongs to it. Never replay it on the map.
            const bool modal = map_modal_open();
            const bool army_picking = army_map_active();
            // Keep the map cursor current even while a modal owns all pointer input.
            if (const auto* move = std::get_if<event::MouseMove>(&e)) {
                cursor_x = move->x;
                cursor_y = move->y;
            }
            if (const auto* focus = std::get_if<event::FocusChanged>(&e); focus && !focus->gained) {
                key_w = key_a = key_s = key_d = key_q = key_e = false;
                if (left_down)
                    camera.release_pan();
                left_down = right_down = false;
            }
            const std::string_view pause_binding =
                menu ? std::string_view(menu->settings().keys[static_cast<std::size_t>(pat::ui::KeyAction::Pause)])
                     : std::string_view("space");
            const auto shortcut = campaign_shortcuts.handle_event(
                e, ui ? ui->context() : nullptr, pause_binding,
                !time_bar || modal || army_picking || decision.has_value() || story_pause.has_value() ||
                    before_campaign_sheet.has_value());
            if (shortcut.consumed) {
                if (shortcut.toggle_pause)
                    time_bar->toggle_pause();
                continue;
            }
            if (const auto* key = std::get_if<event::Key>(&e);
                ai_window && key && key->scancode == kScancodeF6) {
                if (key->down && !key->repeat) {
                    if (ai_window->visible()) {
                        ai_window->show(false);
                        close_ai();
                    } else if (!modal && (!campaign || begin_campaign_sheet())) {
                        if (tooltips)
                            tooltips->close_all();
                        ai_window->show(true);
                        refresh_ai();
                    }
                }
                continue;
            }
            const bool ui_consumed = ui != nullptr && ui->handle_event(e);
            if (!running) {
                // A quit confirmation hides its sheet. Do not send queued input to the order underneath.
                break;
            }
            if ((modal || (army_picking && !army_map_active())) &&
                (std::holds_alternative<event::MouseMove>(e) || std::holds_alternative<event::MouseButton>(e) ||
                 std::holds_alternative<event::MouseWheel>(e))) {
                if (tooltips && ((house_book && house_book->visible()) || (marriage && marriage->visible()) ||
                                 (court_windows && court_windows->visible()) ||
                                 (army_windows && army_windows->visible()))) {
                    tooltips->handle_event(e);
                }
                continue;
            }
            if (const auto* key = std::get_if<event::Key>(&e);
                key && key->down && !key->repeat && key->scancode == scancode::enter && dev_input &&
                ui->context()->GetFocusElement() == dev_input) {
                const auto snapshot = runner->latest_snapshot();
                const auto request = pat::sim::events::console_request(dev_input->GetValue(), *snapshot, *dev_events, opt.dev);
                dev_result = request.error.empty() ? request.output : request.error;
                if (request.command) {
                    dev_result = runner->submit(*request.command) ? "Queued for next tick" : "Command queue full";
                }
                if (request.ticks != 0) {
                    runner->set_speed(pat::sim::Speed::Paused);
                    runner->step(request.ticks);
                    dev_result = "Advancing ordinary simulation ticks to the requested date";
                }
                if (request.reload && hot_reload) {
                    const auto reloaded = hot_reload->poll();
                    dev_result = reloaded ? "Event files validated; reload queued if changed" : reloaded.error().message;
                }
                dev_input->SetValue("");
                continue;
            }
            if (tooltips) {
                tooltips->handle_event(e);
            }
            if (std::holds_alternative<event::Quit>(e)) {
                if (before_campaign_sheet) {
                    pause_session->request_quit(reset_campaign_sheet());
                } else if (summary && summary->visible()) {
                    running = false;
                } else if (pause_session && (pause_session->active() || !menu->visible())) {
                    pause_session->request_quit();
                } else {
                    running = false;
                }
            } else if (const auto* key = std::get_if<event::Key>(&e)) {
                if (modal && key->scancode != scancode::f11) {
                    continue;
                }
                if (tooltip_was_open && key->scancode == scancode::escape) {
                    continue;  // Escape closes a tooltip before its inspector.
                }
                if (army_picking && key->scancode == scancode::escape) {
                    if (key->down && !key->repeat && army_map_active())
                        army_windows->leave_map();
                    continue;
                }
                if (province && province_open && key->down && !key->repeat &&
                    key->scancode == scancode::escape && !event_was_open && !(menu && menu->visible())) {
                    province_open = false;
                    province->show(false);
                    if (tooltips) {
                        tooltips->close_all();
                    }
                    continue;
                }
                if (ui_consumed) {
                    continue;
                }
                const bool down = key->down;
                if (event_window && event_window->visible() && key->scancode != scancode::f11) {
                    continue;  // an important event is modal: the game keys sleep until it is answered (Esc does nothing)
                }
                if (key->scancode == kScancodeW || key->scancode == kScancodeUp) key_w = down;
                if (key->scancode == kScancodeS || key->scancode == kScancodeDown) key_s = down;
                if (key->scancode == kScancodeA || key->scancode == kScancodeLeft) key_a = down;
                if (key->scancode == kScancodeD || key->scancode == kScancodeRight) key_d = down;
                if (key->scancode == kScancodeQ) key_q = down;
                if (key->scancode == kScancodeE) key_e = down;
                if (army_picking && key->scancode != scancode::f11)
                    continue;
                if (down && !key->repeat) {
                    if (key->scancode == scancode::escape) {
                        if (character && character_visible) {
                            if (character->cancel_education()) {
                                continue;
                            }
                            character_visible = false;
                            character->show(false);
                            if (hud) {
                                hud->set_active_nav({});
                            }
                        } else if (pause_session) {
                            pause_session->open();
                        } else {
                            running = false;
                        }
                    } else if (key->scancode == scancode::f11) {
                        window.set_fullscreen(!window.is_fullscreen());
                    } else if (key->scancode == kScancodeV) {
                        renderer->set_vsync(!renderer->vsync());
                        PAT_LOG_INFO("spike", "vsync {}", renderer->vsync() ? "on" : "off");
                    } else if (key->scancode == kScancodeF5) {
                        renderer->reload_shaders_if_changed();
                        view->reload_shaders_if_changed();
                    } else if (key->scancode == kScancodeN) {
                        // Toggle the day-night cycle (the speed of the cycle is the owner's decision, issue #25).
                        if (sun_by_time && day_seconds > 0.0f) {
                            sun_by_time = false;
                            day_seconds = 0.0f;
                        } else {
                            sun_by_time = true;
                            day_seconds = 90.0f;
                        }
                        PAT_LOG_INFO("spike", "day-night cycle {} ({} s per day)", sun_by_time ? "on" : "off", day_seconds);
                    } else if (key->scancode == kScancodeL) {
                        labels_on = !labels_on;
                    } else if (key->scancode == scancode::f4 && hud != nullptr) {
                        hud_visible = !hud_visible;
                        hud->show(hud_visible);
                        refresh_agenda();
                        if (overlays) {
                            overlays->show(hud_visible);
                        }
                        if (province) {
                            province->show(hud_visible && province_open);
                            if (!hud_visible && province_open && tooltips) {
                                tooltips->close_all();
                            }
                        }
                    } else if (key->scancode == scancode::f3 && character != nullptr) {
                        character_visible = !character_visible;
                        character_refresh = 1.0e9f;
                        character->show(character_visible);
                        if (hud != nullptr) {
                            hud->set_active_nav(character_visible ? std::string_view("dynasty") : std::string_view{});
                        }
                    } else if (key->scancode == scancode::f2 && !m1 && ui != nullptr &&
                               ui->context()->GetNumDocuments() > 0) {
                        Rml::ElementDocument* doc = ui->context()->GetDocument(0);
                        const bool show = !doc->IsVisible();
                        Rml::ElementDocument* readout = find_demo_readout();
                        for (Rml::ElementDocument* d : {doc, readout}) {
                            if (d == nullptr) {
                                continue;
                            }
                            if (show) {
                                d->Show(Rml::ModalFlag::None, d == doc ? Rml::FocusFlag::Auto : Rml::FocusFlag::None);
                            } else {
                                d->Hide();
                            }
                        }
                    } else if ((key->mods & event::mod::alt) != 0 && key->scancode >= kScancode1 &&
                               key->scancode < kScancode1 + pat::ui::HudWindow::kNavCount && hud != nullptr) {
                        // Alt+1..9 keep their original entries, Alt+0 toggles the agenda.
                        hud->press_nav(pat::ui::HudWindow::nav_key(key->scancode - kScancode1));
                    } else if (key->scancode >= kScancode1 && key->scancode < kScancode1 + 5 && time_bar != nullptr) {
                        // 1..5: game speed, as in the mockup; the map mode moved to M.
                        time_bar->press_speed(key->scancode - kScancode1 + 1);
                    } else if (key->scancode == kScancodeM && hud != nullptr) {
                        hud->press_mode(hud->next_mode());
                    }
                }
            } else if (const auto* resized = std::get_if<event::Resized>(&e)) {
                if (!offscreen) {
                    renderer->resize({resized->pixel_w, resized->pixel_h});
                }
                ui_scale = design_ui_scale(renderer->size(), opt.user_ui_scale);
                if (ui) {
                    ui->resize(renderer->size(), ui_scale);
                }
                PAT_LOG_INFO("spike", "resized to {}x{} px", resized->pixel_w, resized->pixel_h);
            } else if (const auto* scale = std::get_if<event::ScaleChanged>(&e)) {
                (void)scale;  // the UI scale follows the window height, not the OS scale
                if (ui) {
                    ui->resize(renderer->size(), ui_scale);
                }
                PAT_LOG_INFO("spike", "display scale changed to {:.3f}", ui_scale);
            } else if (const auto* move = std::get_if<event::MouseMove>(&e)) {
                if (left_down) {
                    camera.drag_pan(move->dx, move->dy, height_px, frame_dt);
                    if (std::hypot(cursor_x - press_x, cursor_y - press_y) > 4.0f) {
                        dragged = true;
                    }
                }
                if (right_down) {
                    camera.rotate(move->dx * 0.005f, move->dy * 0.004f);
                }
            } else if (const auto* button = std::get_if<event::MouseButton>(&e)) {
                if (ui_consumed) {
                    if (!button->down && button->button == 1) {
                        left_down = false;
                        camera.release_pan();
                    } else if (!button->down && button->button == 3) {
                        right_down = false;
                    }
                    continue;
                }
                if (button->button == 1) {
                    if (button->down) {
                        left_down = true;
                        dragged = false;
                        press_x = button->x;
                        press_y = button->y;
                        camera.begin_pan();
                    } else {
                        const bool map_press = left_down;
                        left_down = false;
                        camera.release_pan();
                        if (map_press && !dragged) {
                            Vec3 p;
                            const auto raster = ground_at(button->x, button->y, p)
                                                    ? picker.province_at(p.x, p.y) : std::uint16_t{0};
                            if (army_picking) {
                                // A marching route can cross counties outside the playable holdings.
                                army_windows->pick(raster);
                                if (tooltips)
                                    tooltips->close_all();
                                continue;
                            }
                            selected = interactive(raster);
                            province_open = selected != 0;
                            province_dirty = true;
                            if (province) {
                                province->show(hud_visible && province_open);
                                if (hud_visible && province_open) {
                                    play_interface_sound(UiContext::Activation::Paper);
                                }
                            }
                            if (tooltips) {
                                tooltips->close_all();
                            }
                        }
                    }
                } else if (button->button == 3) {
                    right_down = button->down;
                }
            } else if (const auto* wheel = std::get_if<event::MouseWheel>(&e)) {
                if (ui_consumed) {
                    continue;  // scrolling a UI list, not zooming the map
                }
                Vec3 p = camera.focus();
                if (cursor_x < 0.0f || !ground_at(cursor_x, cursor_y, p)) {
                    p = camera.focus();
                }
                camera.zoom_towards(p, wheel->y);
            }
        }

        if (!running) {
            break;
        }
        if (pause_session) {
            pause_session->update();
        }
        if (map_modal_open()) {
            key_w = key_a = key_s = key_d = key_q = key_e = false;
            if (left_down) {
                camera.release_pan();
            }
            left_down = right_down = false;
        }
        const FrameStep step = clock.advance(frame_start);

        // Load the version first. A concurrent publication must still reach a later frame
        // when a command causes the runner to publish just before pausing.
        const std::uint64_t frame_version = runner ? runner->snapshot_version() : 0;
        if (runner) {
            adopt_world(runner->latest_snapshot());
        }
        if (council && council->visible()) {
            council->update();
        }
        if (relations && relations->visible()) {
            relations->update();
        }
        if (decision_sent &&
            decision_sent->result.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto done = std::move(*decision_sent);
            decision_sent.reset();
            const auto result = done.result.get();
            if (result.world && (!world_snapshot || world_snapshot->today() < result.world->today())) {
                adopt_world(result.world);
            }
            if (done.complete) {
                done.complete(result);
            } else if (decision && result.world) {
                if (story_pause) {
                    if (summary_due()) {
                        finish_story();
                    } else if (result.outcome == pat::sim::Rejection::None) {
                        // ChooseEventOption records the answer. E11 commits its effects on the next pass.
                        // Keep the modal locked through publication, even if the player had paused the game.
                        story_pause->choice_tick = result.world->calendar().tick_count();
                        runner->step(1);
                    } else if (!show_story(story_pause->resume, story_pause->from_review)) {
                        finish_story();
                    }
                } else if (result.outcome == pat::sim::Rejection::None) {
                    event_window->close();
                    decision.reset();
                    time_bar->press_speed(speed_before_event == 0 ? 1 : speed_before_event);
                    speed_before_event = 0;
                } else {
                    // A candidate can cease to qualify on the day the order arrives.
                    decision = pat::spike::succession_card(ui_loc, *world_snapshot, decision->beat);
                    event_window->show_event(decision->snapshot);
                }
            }
        }
        if (story_pause && story_pause->choice_tick &&
            world_snapshot->calendar().tick_count() > *story_pause->choice_tick) {
            finish_story();
        }
        if (marriage && !decision_sent) {
            marriage->publish(world_snapshot);
        }
        if (pending_ai_close && !decision_sent && !quit_after_decision) {
            pending_ai_close = false;
            close_ai();
        }
        refresh_ai();
        if (quit_after_decision && !decision && !decision_sent) {
            quit_after_decision = false;
            if (before_campaign_sheet)
                deferred_resume_speed = reset_campaign_sheet();
            pause_session->request_quit(std::exchange(deferred_resume_speed, std::nullopt));
        }
        if (summary && !decision_sent && !menu->visible() && !pause_session->active() && summary_due()) {
            runner->set_speed(pat::sim::Speed::Paused);
            const auto& ending = world_snapshot->game().setup;
            const auto names = campaign_names(*world_snapshot);
            const auto result = pat::game::build_final_screen_view(
                ui_loc, *world_snapshot, session.game_rules, session.scored, session.succession, names);
            if (result.outcome != pat::ui::FinalOutcome::None) {
                (void)reset_campaign_sheet();
                last_result = ending.status;
                last_result_flags = ending.flags;
                story_pause.reset();
                decision.reset();
                event_window->close();
                marriage->reset();
                if (council) {
                    council->reset();
                }
                if (relations) {
                    relations->reset();
                }
                close_inspectors();
                agenda_open = false;
                refresh_agenda();
                hud->set_active_nav({});
                if (province && province_open) {
                    province_open = false;
                    province->show(false);
                }
                summary->set_snapshot(result);
                summary->show(true);
            }
        }
        if (goals && goals->visible() && !decision_sent) {
            refresh_goals();
        }
        if (treasury_windows && treasury_windows->visible() && !decision_sent)
            treasury_windows->publish(world_snapshot);
        if (court_windows && court_windows->visible() && !decision_sent) {
            court_windows->publish(world_snapshot);
            hud->set_active_nav(court_windows->active_nav());
        }
        if (army_windows && army_windows->visible() && !decision_sent) {
            army_windows->publish(world_snapshot);
            if (army_windows->visible())
                hud->set_active_nav("army");
        }
        if (family_play && !before_campaign_sheet && world_snapshot && !menu->visible() && !pause_session->active() &&
            !event_window->visible() && !decision_sent && !(marriage && marriage->visible()) &&
            !(summary && summary->visible()) && !reviewing_order() &&
            !show_story(runner ? runner->speed() : pat::sim::Speed::Paused, false)) {
            if (court_windows && court_windows->attention_needed(world_snapshot)) {
                open_court(CourtWindows::Page::Bulletin);
            } else if (army_windows && army_windows->attention_needed()) {
                open_army(true);
            } else if (succession) {
                // A pending story takes precedence, but must not consume a council scheduled for the same day.
                const int day = world_snapshot->today().days() - world_snapshot->game().setup.start_date.days();
                if (const auto beat = pat::spike::council_due(last_council_day, day)) {
                    show_card(pat::spike::succession_card(ui_loc, *world_snapshot, *beat));
                }
                last_council_day = day;
            }
        }
        if (opt.pause_save_smoke) {
            if (const auto ok = pause_smoke.advance(*pause_session, *menu, *runner)) {
                if (!*ok) {
                    PAT_LOG_ERROR("spike", "pause save smoke: unexpected screen or restored world");
                    return 1;
                }
                std::printf("restored=%016llx\n", static_cast<unsigned long long>(world_snapshot->compute_hash().total));
                return 0;
            }
        }
        if (opt.menu_restore_smoke) {
            if (!menu->visible()) {
                if (runner->speed() != pat::sim::Speed::Paused || !world_snapshot) {
                    return 1;
                }
                std::printf("restored=%016llx\n", static_cast<unsigned long long>(world_snapshot->compute_hash().total));
                return 0;
            }
            if (menu->screen() != pat::ui::MenuScreen::World || menu->dialog() != pat::ui::MenuDialog::None) {
                PAT_LOG_ERROR("spike", "menu restore smoke: restore failed");
                return 1;
            }
            if (menu->world_ready()) {
                menu->press_enter();
            }
        }
        if (live_event && live_event->refresh(*runner, *world_snapshot, ui_loc)) {
            if (tooltips) {
                tooltips->close_all();
            }
            if (const auto& shown = live_event->shown()) {
                event_window->show_event({shown->window});
            } else {
                event_window->close();
            }
        }
        if (opt.live_event_smoke && live_event) {
            // Drive the same window and handler as a click (without a monitor or unstable screen
            // coordinates).
            const auto tick = world_snapshot->calendar().tick_count();
            const auto head = live_event->head().index();
            const auto& people = world_snapshot->characters();
            const auto fixed = pat::core::Fixed32::from_int;
            if (event_window->visible() && !live_event->waiting()) {
                const auto& shown = event_window->snapshot();
                const bool first = tick == 1 && people.health[head] > fixed(54) && people.health[head] <= fixed(55);
                const bool healed = people.health[head] > fixed(62) && people.health[head] <= fixed(63);
                const bool second = tick == 3 && healed;
                if ((!first && !second) || shown.placeholder || shown.event.options.size() != 2 ||
                    !event_window->explanation("event:0") || runner->speed() != pat::sim::Speed::Paused ||
                    !event_window->choose(0) || !event_window->visible() || !live_event->waiting()) {
                    PAT_LOG_ERROR("spike", "live event smoke: invalid offer or submission at tick {}", tick);
                    return 1;
                }
                (void)event_window->choose(0);  // repeat while the first submission awaits publication
            } else if (!event_window->visible() && tick >= 5) {
                const auto expected_speed = static_cast<pat::sim::Speed>(opt.sim_speed);
                if (tick != 5 || people.health[head] <= fixed(62) || people.health[head] > fixed(63) ||
                    people.stress[head] != fixed(32) ||
                    runner->speed() != expected_speed || !world_snapshot->event_state().queue.empty()) {
                    PAT_LOG_ERROR("spike", "live event smoke: choice applied incorrectly at tick {}", tick);
                    return 1;
                }
                PAT_LOG_INFO("spike",
                             "live event smoke: two real choices applied once at the requested speed");
                return 0;
            }
            if (now_ns() > live_smoke_deadline) {
                PAT_LOG_ERROR("spike", "live event smoke: event queue did not advance");
                return 1;
            }
        }
        // Capture mode: the task of this draw, its look at the first frame and the pose of its frame.
        const CaptureTask* capture_task = nullptr;
        float capture_time_s = 0.0f;
        float capture_u_frames = 0.0f;  // timeline position of this draw, in frames
        bool capture_save = false;
        int capture_samples = 1;           // draws blended into the saved frame
        bool capture_sample_draw = false;  // this draw is one of several samples of the frame
        bool capture_first_sample = false;
        double capture_scene_s = 0.0;  // the time of a scene at this draw
        if (capturing) {
            if (capture_index >= capture_tasks.size()) {
                running = false;
            } else {
                capture_task = &capture_tasks[capture_index];
                if (!capture_task_started) {
                    apply_look(*capture_task->look);
                    capture_task_started = true;
                    scenery_eye.reset();
                    capture_frame = 0;
                    capture_pass = 0;
                    capture_sub = 0;
                    PAT_LOG_INFO("spike", "capture {}: {} ({} frame(s))", capture_index + 1, capture_task->name,
                                 capture_task->schedule.frames);
                    if (capture_task->scene != nullptr) {
                        if (!teaser) {
                            PAT_LOG_ERROR("spike",
                                          "ui scene '{}' needs the interface (--scenario m1, no --no-ui)",
                                          capture_task->name);
                            return 1;
                        }
                        const auto missing = teaser->begin(capture_task->scene->script);
                        if (!missing.empty()) {
                            PAT_LOG_ERROR("spike",
                                          "ui scene '{}': the game has no window '{}'",
                                          capture_task->name,
                                          missing.front());
                            return 1;
                        }
                    }
                    capture_ground.clear();
                    if (capture_task->flight && capture_task->ground_smooth_s > 0.0f) {
                        // Ground height under the target, smoothed along the flight with a zero-phase box
                        // filter (three passes, about a gaussian), so the camera altitude does not follow
                        // every bump.
                        const auto& sched = capture_task->schedule;
                        std::vector<float> raw(static_cast<std::size_t>(sched.frames));
                        for (std::int32_t i = 0; i < sched.frames; ++i) {
                            const auto pose =
                                capture_task->path.sample(capture_u(*capture_task, static_cast<float>(i)));
                            raw[static_cast<std::size_t>(i)] = picker.height_at(
                                geometry.width * pose.focus_x, geometry.height * pose.focus_y);
                        }
                        const int half = std::max(1,
                                                  static_cast<int>(capture_task->ground_smooth_s *
                                                                   static_cast<float>(sched.fps) / 3.0f));
                        const int last = static_cast<int>(raw.size()) - 1;
                        for (int pass = 0; pass < 3; ++pass) {
                            std::vector<float> next(raw.size());
                            for (int i = 0; i <= last; ++i) {
                                double sum = 0.0;
                                for (int k = -half; k <= half; ++k) {
                                    sum += raw[static_cast<std::size_t>(std::clamp(i + k, 0, last))];
                                }
                                next[static_cast<std::size_t>(i)] = static_cast<float>(sum / (2 * half + 1));
                            }
                            raw = std::move(next);
                        }
                        capture_ground = std::move(raw);
                    }
                    if (!opt.capture_log.empty() && capture_task->flight && capture_task->scene == nullptr &&
                        capture_log_file == nullptr) {
                        capture_log_file = std::fopen(pat::core::path_to_utf8(opt.capture_log).c_str(), "w");
                        if (capture_log_file != nullptr) {
                            std::fprintf(capture_log_file,
                                         "shot,frame,eye_x,eye_y,eye_z,focus_x,focus_y,focus_z,focus_raw_z,"
                                         "eye_ground_z,"
                                         "distance,pitch,fov,day\n");
                        }
                    }
                    capture_day_frac = 0.0f;
                }
                if (capture_task->scene != nullptr) {
                    // The instant of this draw: the frame itself, or (a supersampled scene) the middle of the
                    // part of the frame this sample stands for. Settling draws wait at the instant of the
                    // first sample, so the time of a scene never steps back (a press that flickered would
                    // give a second click).
                    const int settle_draws = capture_frame == 0 ? opt.warmup_frames : opt.settle_frames;
                    const int samples = std::max(capture_task->samples, 1);
                    const int sample = capture_pass - settle_draws;  // < 0 while settling
                    capture_samples = samples;
                    capture_sample_draw = sample >= 0 && samples > 1;
                    capture_first_sample = sample == 0;
                    const double position = std::max(0.0,
                                                     static_cast<double>(capture_frame) +
                                                         (std::max(sample, 0) + 0.5) / samples - 0.5);
                    pat::game::apply_pose(
                        camera,
                        capture_task->path.sample(capture_task->schedule.path_u_at(position)),
                        geometry);
                    capture_scene_s = position / static_cast<double>(capture_task->schedule.fps);
                    capture_time_s = samples > 1 ? static_cast<float>(capture_scene_s)
                                                 : capture_task->schedule.time_s(capture_frame);
                    capture_save = capture_pass + 1 >= settle_draws + samples;
                } else {
                    // Position of this draw on the timeline, in frames: the shutter is centred on the frame
                    // time.
                    const float shutter_offset =
                        opt.subframes > 1
                            ? ((static_cast<float>(capture_sub) + 0.5f) / static_cast<float>(opt.subframes) -
                               0.5f) *
                                  opt.shutter
                            : 0.0f;
                    const float timeline = static_cast<float>(capture_frame) + shutter_offset;
                    capture_u_frames = timeline;
                    const float path_u = capture_u(*capture_task, timeline);
                    pat::game::apply_pose(camera, capture_task->path.sample(path_u), geometry);
                    if (const auto day = capture_task->path.day_at(path_u)) {
                        const float whole_day = std::floor(*day);
                        opt.date_set = true;
                        opt.date_override = pat::sim::Date::from_days(static_cast<std::int32_t>(whole_day));
                        capture_day_frac = *day - whole_day;
                    }
                    capture_time_s =
                        std::max(static_cast<float>(static_cast<double>(timeline) /
                                                    static_cast<double>(capture_task->schedule.fps)),
                                 0.0f);
                    const int draws =
                        (capture_sub > 0 ? 0 : (capture_frame == 0 ? opt.warmup_frames : opt.settle_frames)) +
                        1;
                    capture_save = capture_pass + 1 >= draws;
                }
            }
        }

        // The date the map shows: the simulation's, or the fixed one of --date / --season (screenshots).
        const pat::sim::Date season_date = opt.date_set ? opt.date_override
                                           : world_snapshot ? world_snapshot->today()
                                                            : pat::sim::Date::from_ymd(1703, 1, 1);
        if (world_snapshot) {
            day_of_year = season_date.day_of_year();
            const auto version = frame_version;
            if (province && province_open && hud_visible &&
                (province_dirty || province_seen_version != version)) {
                const auto id = selected_estate();
                const auto options = economy_options(*world_snapshot);
                const auto& rules = session.economy_rules ? *session.economy_rules : province_default_rules;
                const auto manager = treasury_windows && session.economy_rules
                                         ? pat::sim::game::player_dynasty(*world_snapshot)
                                         : pat::sim::DynastyId{};
                province->set_snapshot(
                    pat::game::province_snapshot(ui_loc, *world_snapshot, id, rules, options, manager));
                if (tooltips) {
                    tooltips->refresh();
                }
                province_seen_version = version;
                province_dirty = false;
            }
            if (version != seen_version) {
                seen_version = version;
                const std::size_t provinces = map.province_list.size();
                std::vector<std::uint32_t> owners =
                    pat::game::owner_palette(*world_snapshot, provinces, map_to_world);
                if (owners != last_owner_palette) {
                    view->set_palette(MapMode::Owners, owners);
                    last_owner_palette = std::move(owners);
                    if (refresh_overlay_map) {
                        refresh_overlay_map();
                    }
                }
                pat::ui::StabilityMapView stability_map;
                if (court_windows && runner && hud) {
                    const auto context = court_context(*world_snapshot);
                    const bool active = pat::game::crisis_player_active(context);
                    hud->set_nav_available("court", active);
                    hud->set_nav_available("army", army_windows && pat::game::army_available(army_context(*world_snapshot)));
                    hud->set_nav_available("intrigue", active);
                    if (active)
                        stability_map = pat::game::build_stability_map_view(context, provinces, map_to_world);
                    if (!stability_map.available && hud->map_mode() == "stability") {
                        view->set_mode(MapMode::Owners);
                        hud->set_map_mode("political");
                    }
                    hud->set_stability_map(stability_map);
                }
                auto mood = stability_map.available
                                ? std::move(stability_map.colours)
                                : pat::game::development_palette(*world_snapshot, provinces, map_to_world);
                if (mood != last_mood_palette) {
                    view->set_palette(MapMode::Mood, mood);
                    last_mood_palette = std::move(mood);
                }
                if (time_bar) {
                    time_bar->set_date(pat::game::format_date(ui_loc, world_snapshot->today()));
                }
                if (hud && family_play) {
                    update_affairs();
                } else if (hud && m1) {
                    // Restored games carry their player; observer scenarios retain the demo viewpoint.
                    pat::ui::HudSnapshot made = pat::game::make_hud(
                        *world_snapshot, pat::game::viewpoint_dynasty(*world_snapshot), current_hud_options());
                    if (opt.lang == "en") {
                        made.house = pat::spike::teaser_latin_house(made.house);
                    }
                    hud->set_snapshot(made);
                }
            }
            if (time_bar && runner && !teaser) {
                const pat::sim::Speed sp = runner->speed();
                time_bar->set_speed(sp == pat::sim::Speed::Unlimited ? 5 : static_cast<int>(sp));
            }
            character_refresh += frame_dt;
            const bool reading_book = house_book && house_book->visible();
            if (character && (character_visible || reading_book || (family && family->visible())) &&
                character_refresh >= 0.25f && !teaser) {
                character_refresh = 0.0f;
                if (reading_book && family_version != version) {
                    update_book();
                    family_version = version;
                    if (tooltips) {
                        tooltips->refresh();
                    }
                } else if (family && family->visible() && family_version != version) {
                    family->set_snapshot(pat::game::family_tree_snapshot(
                        ui_loc, *world_snapshot, family_root, &marriage_rules(), &session.succession, campaign_definition));
                    family_version = version;
                }
                if (!world_snapshot->exists(shown_character)) {
                    if (family_play) {
                        const auto house = pat::game::viewpoint_dynasty(*world_snapshot);
                        shown_character = world_snapshot->dynasties().head[house.index()];
                    } else {
                        shown_character = pat::game::pick_character(*world_snapshot, 7);
                    }
                }
                if (character_visible && shown_character.valid()) {
                    const auto claim_content = runner ? runner->installed_rules() : pat::sim::CommandContent{};
                    pat::ui::CharacterSnapshot next = pat::game::character_snapshot(
                        ui_loc, *world_snapshot, shown_character, session.traits.get(), session.demography,
                        &marriage_rules(), &session.succession, &claim_content, campaign_definition);
                    if (family_play && !next.archived) {
                        next.can_designate_heir =
                            pat::spike::appointment(*world_snapshot, shown_character).has_value();
                    }
                    if (!(next == character->snapshot())) {
                        character->set_snapshot(next);
                    }
                    if (relations) {
                        relations->update_card(*character, world_snapshot, shown_character);
                    }
                }
            }
        }
        const auto notices_clear = [&] {
            return hud_visible && !map_modal_open() && !character_visible && !province_open && !agenda_open;
        };
        if (journal)
            journal->update(frame_dt, notices_clear());
        if (feud_toasts)
            feud_toasts->update(frame_dt, notices_clear());
        logic_steps += static_cast<std::uint64_t>(step.fixed_steps);

        // Camera: keyboard movement and a scripted path for --bench.
        if (capture_task != nullptr) {
            // posed above
        } else if (opt.bench && opt.view_dist <= 0.0f) {  // with --view the bench measures that fixed pose
            const float u = static_cast<float>(bench_frame) / static_cast<float>(opt.bench_frames);
            const float tau = 6.2831853f;
            const float s = 0.5f - 0.5f * std::cos(tau * u);  // zoom out -> in -> out
            const float dist = std::exp(std::log(limits.max_distance) * (1.0f - s) + std::log(limits.min_distance) * s);
            camera.set_distance(dist);
            camera.set_focus(geometry.width * (0.5f + 0.22f * std::sin(tau * u * 2.0f)),
                             geometry.height * (0.5f + 0.18f * std::sin(tau * u * 1.5f)));
            camera.set_yaw(0.9f * std::sin(tau * u));
        } else {
            const float speed = camera.distance() * 0.8f;
            camera.move((key_d ? 1.0f : 0.0f) - (key_a ? 1.0f : 0.0f), (key_w ? 1.0f : 0.0f) - (key_s ? 1.0f : 0.0f),
                        speed, frame_dt);
            camera.rotate(((key_e ? 1.0f : 0.0f) - (key_q ? 1.0f : 0.0f)) * 1.2f * frame_dt, 0.0f);
            camera.update(frame_dt);
        }
        if (interactive_camera) {
            camera.follow_terrain(picker, frame_dt);
        } else {
            camera.set_focus_height(picker.height_at(camera.focus().x, camera.focus().y));
        }
        if (capture_task != nullptr && !capture_ground.empty()) {
            // Smoothed ground (see above), interpolated between the frames for a sub-frame.
            const float f = std::clamp(capture_u_frames, 0.0f, static_cast<float>(capture_ground.size() - 1));
            const auto i0 = static_cast<std::size_t>(f);
            const std::size_t i1 = std::min(i0 + 1, capture_ground.size() - 1);
            camera.set_focus_height(capture_ground[i0] +
                                    (capture_ground[i1] - capture_ground[i0]) * (f - static_cast<float>(i0)));
        }

        const auto label_space = [&](std::vector<LabelScreenRect>& blocked) {
            blocked.clear();
            LabelLayoutInput space;
            space.viewport_w = width_px;
            space.viewport_h = height_px;
            space.content_rect = {0.0f, 0.0f, width_px, height_px};
            space.city_opacity = city_label_opacity(camera);
            const auto add = [&](Rml::Element* element) {
                if (element && element->IsVisible(true) &&
                    element->GetComputedValues().display() != Rml::Style::Display::None &&
                    element->GetOffsetWidth() > 0.0f &&
                    element->GetOffsetHeight() > 0.0f) {
                    blocked.push_back({element->GetAbsoluteLeft(), element->GetAbsoluteTop(),
                                       element->GetAbsoluteLeft() + element->GetOffsetWidth(),
                                       element->GetAbsoluteTop() + element->GetOffsetHeight()});
                }
            };
            // Map panels live at document roots. Avoid searching each visible panel's
            // entire tree (including long lists) for every kind of window on every frame.
            for (int i = 0; ui && i < ui->context()->GetNumDocuments(); ++i) {
                auto* document = ui->context()->GetDocument(i);
                if (!document || !document->IsVisible())
                    continue;
                for (int j = 0; j < document->GetNumChildren(); ++j) {
                    auto* child = document->GetChild(j);
                    const auto& id = child->GetId();
                    // The alert strip may span empty space. Reserve only the active rows.
                    // Hover tips and the transparent history dismiss layer must not move map labels.
                    if (hud_visible && id == "hud-alerts") {
                        for (int k = 0; k < child->GetNumChildren(); ++k)
                            add(child->GetChild(k));
                        continue;
                    }
                    const bool fixed =
                        hud_visible && (id == "topbar" || id == "nav" || id == "statusbar" || id == "minimap" ||
                                        id == "season" || id == "hud-founder-risk" || id == "influence-notice" ||
                                        id == "influence-history");
                    if (fixed || child->IsClassSet("folio") || child->IsClassSet("sheet-window") ||
                        id == "agenda" || id == "province-inspector")
                        add(child);
                }
            }
            space.occlusions = blocked;
            return space;
        };
        bool selection_plate_visible = false;
        if (overlays) {
            // Overlays follow the camera and the date: the view rectangle and the scale of the minimap, the season,
            // the caption over the realm and the plate of the selected province (placed over their map points).
            const pat::ui::MinimapView mv = pat::game::minimap_view(camera.focus().x, camera.focus().y,
                                                                    camera.distance(), camera.fov_y(), aspect,
                                                                    geometry.width, geometry.height);
            overlays->set_view(mv);
            overlays->set_scale_km(pat::game::scale_label_km(mv, pat::game::kPlaceholderMapWidthKm));
            overlays->set_season(pat::game::season_of(season_date), season_date.ymd().year);
            const Mat4 vp = camera.view_projection(aspect);
            const auto project = [&](float mx, float my, float& sx, float& sy) {
                const Vec3 ndc = transform_point(vp, Vec3{mx, my, picker.height_at(mx, my)});
                sx = (ndc.x * 0.5f + 0.5f) * width_px;
                sy = (0.5f - ndc.y * 0.5f) * height_px;
                return ndc.z > 0.0f && ndc.z < 1.0f && std::abs(ndc.x) < 1.3f && std::abs(ndc.y) < 1.3f;
            };
            if (army_map_active()) {
                army_windows->project([&](std::uint32_t id, float& x, float& y) {
                    if (id == 0 || id > map.province_list.size())
                        return false;
                    const auto* holding = map.province(static_cast<std::uint16_t>(id));
                    return holding && project(static_cast<float>(holding->centroid_x),
                                              static_cast<float>(holding->centroid_y), x, y);
                });
            }
            float ox = 0.0f;
            float oy = 0.0f;
            // M1 draws the county through the map label layout. A second caption at the
            // centroid lands on top of it for a founded house with a single holding.
            const bool county_labels = named_registry && labels && labels_on;
            // Only a named holding supplied by the actual family session is evidence
            // for this separate UI caption. A no-sim M1 preview has no such owner/name.
            if (has_realm && family_play && !succession_region.empty() && !county_labels &&
                project(realm_center.x, realm_center.y, ox, oy)) {
                std::vector<LabelScreenRect> blocked;
                const auto space = label_space(blocked);
                const LabelScreenRect caption{ox - 380.0f * ui_scale, oy - 35.0f * ui_scale,
                                               ox + 380.0f * ui_scale, oy + 35.0f * ui_scale};
                if (label_rect_available(caption, space)) {
                    overlays->set_region(succession_region);
                    overlays->set_region_anchor(ox, oy);
                } else {
                    overlays->set_region({});
                }
            } else {
                overlays->set_region({});
            }
            if (selected != 0) {
                if (const auto* p = map.province(selected)) {
                    const auto names = named_registry ? m1_province_names() : std::span<const std::string>{};
                    const std::string name =
                        succession ? pat::game::succession_holding_name(ui_loc, map_to_world[selected])
                        : selected < names.size() && !names[selected].empty()
                            ? names[selected]
                            : ui_loc.format("ui.overlay.province_unnamed",
                                            {pat::loc::Arg("n", static_cast<int>(selected))});
                    if (plate_anchor_id != selected || !plate_world_anchor) {
                        plate_world_anchor = province_label_anchor(map, *p, picker, settlements);
                        plate_anchor_id = selected;
                    }
                    const auto plate = project_label_anchor(vp, *plate_world_anchor,
                                                             width_px, height_px);
                    std::vector<LabelScreenRect> blocked;
                    // A real named city already has an unclipped, highlighted map label.
                    // Do not replace it with a second fixed-width RML caption.
                    const bool named_city_label = county_labels && selected < names.size() &&
                                                  !names[selected].empty();
                    if (plate && !named_city_label &&
                        label_plate_available(plate->x, plate->y, label_space(blocked), label_style)) {
                        overlays->set_selection(name);
                        overlays->set_selection_anchor(plate->x, plate->y);
                        selection_plate_visible = true;
                    } else {
                        overlays->set_selection({});
                    }
                } else {
                    overlays->set_selection({});
                }
            } else {
                overlays->set_selection({});
            }
        }

        if (opt.bench && opt.view_dist <= 0.0f && opt.bench_frames >= 10 && bench_frame % (opt.bench_frames / 10) == 0) {
            const auto next = static_cast<MapMode>((bench_frame / (opt.bench_frames / 10)) % 4);
            const auto t0 = std::chrono::steady_clock::now();
            view->set_mode(next);
            max_mode_switch_ms = std::max(
                max_mode_switch_ms,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        }

        if (clock.frame_count() % 15 == 0) {
            renderer->reload_shaders_if_changed();
            view->reload_shaders_if_changed();
            if (ui && ui->reload_if_changed() && !m1 && ui->context()->GetNumDocuments() > 0) {
                populate_demo(ui->context()->GetDocument(0));
            }
        }

        if (opt.demo_tooltip && tooltips && character && clock.frame_count() == 2) {
            // Scripted hover for screenshots: open a three-level tooltip on a skill that has one.
            const auto hover_center = [&](Rml::Element* el) {
                const Event ev = event::MouseMove{el->GetAbsoluteLeft() + el->GetOffsetWidth() * 0.5f,
                                                  el->GetAbsoluteTop() + el->GetOffsetHeight() * 0.5f, 0.0f, 0.0f};
                ui->handle_event(ev);
                tooltips->handle_event(ev);
                ui->update();
            };
            const auto settle = [&](int steps) {
                for (int i = 0; i < steps; ++i) {
                    tooltips->update(0.1f);
                    ui->update();
                }
            };
            Rml::ElementList rows;
            character->document()->GetElementsByClassName(rows, "skill");
            std::vector<Rml::Element*> shown;
            for (Rml::Element* r : rows) {
                if (r->IsVisible(true)) {
                    shown.push_back(r);
                }
            }
            std::size_t pick = 0;
            const auto& explanations = character->snapshot().skill_explanations;
            for (std::size_t i = 0; i < explanations.size() && i < shown.size(); ++i) {
                for (const auto& term : explanations[i].terms) {
                    if (!term.terms.empty() && !term.terms.front().terms.empty()) {
                        pick = i;
                    }
                }
            }
            if (pick < shown.size()) {
                hover_center(shown[pick]);
                settle(6);
                for (std::size_t level = 0; level < 2; ++level) {
                    if (Rml::ElementDocument* d = tooltips->level_document(level)) {
                        Rml::ElementList nested;
                        d->GetElementsByClassName(nested, "nested");
                        if (!nested.empty()) {
                            hover_center(nested.front());
                            settle(6);
                        }
                    }
                }
            }
        }
        // The season of the date (E5-A4): winter share and autumn tint feed the style of the map.
        pat::engine::MapStyle map_style = opt.style;
        if (opt.season_follows_date) {
            pat::game::SeasonLook look = pat::game::season_look(season_date);
            if (capturing && capture_day_frac > 0.0f) {
                // A flight that changes the season: blend the looks of two consecutive days (no daily steps).
                const pat::game::SeasonLook next = pat::game::season_look(season_date + 1);
                look.winter += (next.winter - look.winter) * capture_day_frac;
                look.autumn += (next.autumn - look.autumn) * capture_day_frac;
            }
            map_style.winter = look.winter;
            map_style.autumn = look.autumn;
        }
        // Behind the map: dark navy, or the horizon colour of the season (warm grey in winter, a soft summer
        // blue-grey) when the map is styled.
        const float winter_share = map_style.winter;
        const pat::engine::Color clear =
            opt.season_follows_date || opt.style.winter > 0.0f
                ? pat::engine::Color{0.37f + 0.09f * winter_share, 0.42f + 0.02f * winter_share,
                                     0.49f - 0.08f * winter_share, 1.0f}
                : pat::engine::Color{0.04f, 0.05f, 0.08f, 1.0f};
        hovered = 0;
        if (renderer->begin_frame(clear)) {
            if (ui) {
                const std::int64_t ui_t0 = now_ns();
                if (character && opt.bench) {
                    // Benchmark: the family tab of the character window (cards and badges) under the other layers.
                    character->set_tab("family");
                }
                if (tooltips) {
                    tooltips->update(frame_dt);
                }
                const std::int64_t ui_t1 = now_ns();
                if (capture_task != nullptr && capture_task->scene != nullptr && teaser) {
                    // A teaser scene: the UI clock is the time of the scene, and the script puts the windows where
                    // they are at this moment (docs/dev/capture-howto.md section 7).
                    ui->set_fixed_time(capture_scene_s);
                    teaser->apply(capture_scene_s);
                }
                ui->update();
                if (menu) {
                    if (menu_campaign) {
                        if (auto result = menu_campaign->poll()) {
                            if (!*result) {
                                const auto& error = result->error();
                                PAT_LOG_ERROR("spike", "campaign start: {}", error.message);
                                if (!error.cancelled) {
                                    menu->fail_start(ui_loc.format("ui.menu.campaign.start.failed"));
                                }
                            } else if (result->value().map_to_world != holdings) {
                                menu->fail_start(ui_loc.format("ui.menu.campaign.start.map_changed"));
                            } else {
                                auto& fresh = result->value();
                                if (!fresh.autosave_error.empty()) {
                                    PAT_LOG_WARN("spike", "initial campaign save: {}", fresh.autosave_error);
                                }
                                prepared_session.emplace(std::move(fresh.session));
                                prepared_save = std::make_unique<pat::game::LoadResult>();
                                prepared_save->simulation.emplace(std::move(fresh.simulation));
                                menu->finish_preparation();
                            }
                        } else if (const auto progress = menu_campaign->progress()) {
                            using pat::content::StartStage;
                            const int stage = progress->stage <= StartStage::Map ? 0
                                            : progress->stage <= StartStage::Session ? 1 : 2;
                            // Ready requires the published candidate, not an earlier worker progress update.
                            menu->set_progress(std::min(99, progress->percent), stage);
                        }
                    }
                    if (auto result = menu_restore->poll()) {
                        if (result->outcome == pat::game::LoadOutcome::Ok && result->simulation) {
                            prepared_save = std::move(result);
                            menu->finish_preparation();
                        } else if (pause_session && pause_session->active()) {
                            pause_session->restore_failed(restore_error(ui_loc, result->reason));
                        } else {
                            menu->fail_restore(restore_error(ui_loc, result->reason));
                        }
                    } else if (const auto progress = menu_restore->progress()) {
                        menu->set_progress(progress->percent, static_cast<int>(progress->stage));
                    } else if (menu_prepare >= 0.0f && menu->visible()) {
                        menu_prepare += frame_dt;
                        constexpr float kPrepareSeconds = 4.0f;
                        const int percent = std::min(100, static_cast<int>(menu_prepare / kPrepareSeconds * 100.0f));
                        menu->set_progress(percent, percent < 34 ? 0 : (percent < 67 ? 1 : 2));
                        if (percent >= 100) {
                            menu_prepare = -1.0f;
                        }
                    }
                    menu->update();
                }
                if (summary && summary->visible()) {
                    summary->update();
                }
                if (pause_session) {
                    pause_session->window().update();
                }
                if (opt.bench) {
                    ui_rows_ms.push_back(static_cast<double>(ui_t1 - ui_t0) * 1e-6);
                    ui_update_ms.push_back(static_cast<double>(now_ns() - ui_t1) * 1e-6);
                }
            }

            // Only pick after updating the UI. A panel may have appeared under a stationary cursor.
            bool pointer_blocked = map_modal_open() || (event_window && event_window->visible()) ||
                                   (ui && ui->mouse_over_ui());
#ifdef PAT_SPIKE_HAS_COURT_DIALOGS
            pointer_blocked = pointer_blocked || (court_dialogs && court_dialogs->visible());
#endif
            if (!pointer_blocked && cursor_x >= 0.0f && cursor_x < width_px && cursor_y >= 0.0f &&
                cursor_y < height_px) {
                Vec3 p;
                if (ground_at(cursor_x, cursor_y, p)) {
                    const auto raster = picker.province_at(p.x, p.y);
                    hovered = army_map_active() ? raster : interactive(raster);
                }
            }

            MapFrame frame;
            frame.view_proj = camera.view_projection(aspect);
            frame.eye = camera.eye();
            if (view_desc.lock_scenery && capture_task && capture_task->flight) {
                if (!scenery_eye) {
                    scenery_eye = frame.eye;
                }
                frame.scenery_eye = scenery_eye;
            }
            frame.zoom_fraction = camera.zoom_fraction();
            frame.hovered = hovered;
            frame.selected = selected;
            // The golden hour while the map is winter (or when asked for); before the thaw it hands over to the plain
            // lighting (its haze and sky are tuned for the winter grading).
            const bool golden = opt.lighting_mode == 2 ||
                                (opt.lighting_mode == 0 && (opt.season_follows_date || opt.style.winter > 0.0f) &&
                                 map_style.winter >= 0.5f);
            pat::engine::MapLighting light = golden ? opt.golden_light : opt.light;
            if (!opt.haze_set && preset_haze) {
                light.haze = *preset_haze;
            }
            if (sun_by_time) {
                if (day_seconds > 0.0f) {
                    solar_hour = std::fmod(solar_hour + frame_dt * 24.0f / day_seconds, 24.0f);
                }
                const pat::engine::SunPosition sun = pat::engine::solar_position(solar_hour, day_of_year);
                light.sun_azimuth_deg = sun.azimuth_deg;
                light.sun_elevation_deg = sun.elevation_deg;
            }
            pat::engine::apply_map_quality(pat::engine::map_quality_from_index(map_quality_index), map_style, light);
            if (opt.capture) {
                map_style.capture_dof = opt.capture_dof.value_or(preset_dof.value_or(map_style.painterly));
            }
            pat::engine::apply_shadow_level(shadow_level, light);
            frame.light = light;
            frame.style = map_style;
            // The ink settlement symbols and their names disappear together on the realm overview.
            frame.style.settlements *= city_label_opacity(camera);
            const pat::ui::Season season = pat::game::season_of(season_date);
            using pat::engine::PrecipitationKind;
            frame.precipitation_kind = season == pat::ui::Season::Winter ? PrecipitationKind::Snow
                                       : season == pat::ui::Season::Summer ? PrecipitationKind::Drizzle
                                                                          : PrecipitationKind::Rain;
            frame.weather_day = season_date.days();
            frame.time_s = capturing ? capture_time_s : (static_cast<float>(logic_steps) + step.alpha) / 60.0f;
            frame.capture_mode = opt.capture;
            renderer->push_marker("map");
            view->draw(frame);
            if (labels && labels_on) {
                std::vector<LabelScreenRect> blocked;
                LabelLayoutInput li = label_space(blocked);
                li.view_proj = frame.view_proj;
                li.eye = frame.eye;
                li.pixels_per_unit_at_one = height_px / (2.0f * std::tan(camera.fov_y() * 0.5f));
                li.selected_id = selection_plate_visible && hud_visible ? selected : 0;
                li.highlighted_id = selected;
                renderer->push_marker("labels");
                const std::int64_t label_t0 = opt.bench ? now_ns() : 0;
                label_stats = labels->draw(li, label_style, label_theme);
                if (opt.bench) {
                    label_cpu_ms.push_back(static_cast<double>(now_ns() - label_t0) * 1e-6);
                }
                renderer->pop_marker();
                label_min = std::min(label_min, label_stats.placed);
                label_max = std::max(label_max, label_stats.placed);
            }
            renderer->pop_marker();
            if (ui) {
                renderer->push_marker("ui");
                const std::int64_t ui_t2 = now_ns();
                ui->render();
                if (opt.bench) {
                    ui_render_ms.push_back(static_cast<double>(now_ns() - ui_t2) * 1e-6);
                }
                renderer->pop_marker();
            }
            if (capture_task != nullptr) {
                if (capture_sample_draw && !capture_save) {
                    add_capture_sample(renderer->capture(), capture_first_sample);
                }
                bool capture_write = capture_save;
                std::vector<std::uint8_t> rgba;
                if (capture_save) {
                    if (capture_task->scene == nullptr && capture_task->flight &&
                        capture_log_file != nullptr && capture_sub == 0) {
                        const pat::engine::Vec3 eye = camera.eye();
                        const pat::engine::Vec3 fc = camera.focus();
                        std::fprintf(capture_log_file,
                                     "%s,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.3f\n",
                                     capture_task->name.c_str(),
                                     capture_frame + 1,
                                     eye.x,
                                     eye.y,
                                     eye.z,
                                     fc.x,
                                     fc.y,
                                     fc.z,
                                     picker.height_at(fc.x, fc.y),
                                     picker.height_at(eye.x, eye.y),
                                     camera.distance(),
                                     camera.pitch(),
                                     camera.fov_y(),
                                     static_cast<double>(opt.date_override.days()) +
                                         static_cast<double>(capture_day_frac));
                    }
                    rgba = renderer->capture();
                    if (capture_task->scene != nullptr && capture_samples > 1) {
                        add_capture_sample(rgba, capture_first_sample);
                        const auto count = static_cast<std::uint32_t>(capture_samples);
                        for (std::size_t i = 0; i < rgba.size(); ++i) {
                            rgba[i] = static_cast<std::uint8_t>((capture_accum[i] + count / 2) / count);
                        }
                    } else if (capture_task->scene == nullptr && opt.subframes > 1 && capture_task->flight) {
                        // Motion blur: sum the sub-frames of this frame; the last one writes the averaged
                        // PNG.
                        add_capture_sample(rgba, capture_sub == 0);
                        if (capture_sub + 1 < opt.subframes) {
                            ++capture_sub;
                            capture_pass = 0;
                            capture_write = false;
                        } else {
                            const auto n = static_cast<std::uint32_t>(opt.subframes);
                            for (std::size_t i = 0; i < rgba.size(); ++i) {
                                rgba[i] = static_cast<std::uint8_t>((capture_accum[i] + n / 2) / n);
                            }
                            capture_sub = 0;
                        }
                    }
                }
                if (capture_write) {
                    const PixelSize size = renderer->size();
                    std::filesystem::path file = capture_task->out;
                    if (capture_task->flight) {
                        char name[32];
                        std::snprintf(name, sizeof(name), "frame_%05d.png", capture_frame + 1);
                        file /= name;
                    }
                    const bool ok = pat::engine::write_png_file(file, static_cast<std::uint32_t>(size.w),
                                                                static_cast<std::uint32_t>(size.h), rgba);
                    (ok ? capture_saved : capture_failed) += 1;
                    if (!ok || !capture_task->flight || capture_frame == 0 ||
                        capture_frame + 1 == capture_task->schedule.frames) {
                        PAT_LOG_INFO("spike", "capture {}: {}", pat::core::path_to_utf8(file), ok ? "saved" : "FAILED");
                    }
                    ++capture_frame;
                    capture_pass = 0;
                    if (capture_frame >= capture_task->schedule.frames) {
                        ++capture_index;
                        capture_task_started = false;
                        if (capture_task->scene != nullptr && teaser) {
                            teaser->finish();
                        }
                    }
                } else if (!capture_save) {
                    ++capture_pass;
                }
            }
            if (!capturing && !opt.shot_file.empty() && clock.frame_count() >= 4) {
                const std::vector<std::uint8_t> rgba = renderer->capture();
                const PixelSize size = renderer->size();
                std::vector<std::uint8_t> rgb;
                rgb.reserve(static_cast<std::size_t>(size.w) * static_cast<std::size_t>(size.h) * 3);
                for (std::size_t i = 0; i + 3 < rgba.size(); i += 4) {
                    rgb.insert(rgb.end(), {rgba[i], rgba[i + 1], rgba[i + 2]});
                }
                const bool ok = pat::core::write_png_rgb(opt.shot_file, static_cast<std::uint32_t>(size.w),
                                                         static_cast<std::uint32_t>(size.h), rgb);
                PAT_LOG_INFO("spike", "screenshot {}: {}", opt.shot_file, ok ? "saved" : "FAILED");
                PAT_LOG_INFO("spike", "forest: {} tiles, {} trees", view->last_forest_tile_count(), view->last_tree_count());
                PAT_LOG_INFO("spike", "settlements: {} buildings and markers drawn of {} sites",
                             view->last_building_count(), view->settlement_site_count());
                running = false;
            }
            const bool frame_submitted = renderer->end_frame();
            if (launch_frame_pending) {
                if (!frame_submitted) {
                    // The native launch scene stays in front until teardown; never reveal an empty
                    // game window after a failed first presentation or an unrecoverable device loss.
                    PAT_LOG_ERROR("spike", "startup: the first menu frame could not be submitted");
                    return 1;
                }
                launch.first_frame_presented(window);
                launch_frame_pending = false;
            }
            if (!(pause_session && pause_session->active())) {
                if (council && council->visible()) {
                    council->frame_presented();
                }
                if (relations && relations->visible()) {
                    relations->frame_presented();
                }
                if (army_windows && army_windows->visible()) {
                    army_windows->frame_presented();
                }
                if (treasury_windows && treasury_windows->visible())
                    treasury_windows->frame_presented();
            }
            min_trees = std::min(min_trees, view->last_tree_count());
            max_trees = std::max(max_trees, view->last_tree_count());
            max_buildings = std::max(max_buildings, view->last_building_count());
            max_forest_tiles = std::max(max_forest_tiles, view->last_forest_tile_count());
            min_nodes = std::min(min_nodes, view->last_node_count());
            max_nodes = std::max(max_nodes, view->last_node_count());
        } else {
            const PixelSize target = renderer->size();
            if (launch_frame_pending && target.w > 0 && target.h > 0) {
                PAT_LOG_ERROR("spike", "startup: the renderer could not prepare the first menu frame");
                return 1;
            }
            if (save_frame_bench) {
                std::fprintf(stderr, "bench-save: the renderer could not draw a frame\n");
                return 1;
            }
            SDL_DelayNS(16'000'000);  // Minimized or device lost: do not spin.
        }
        if (opt.hidden) {
            SDL_DelayNS(1'000'000);
        }
        PAT_PROFILE_FRAME();

        if (save_frame_bench) {
            save_frame_bench->record_frame(frame_start);
        }
        if (opt.bench) {
            frame_ms.push_back(static_cast<double>(now_ns() - frame_start) * 1e-6);
            if (renderer->last_gpu_ms() >= 0.0f) {
                gpu_ms.push_back(static_cast<double>(renderer->last_gpu_ms()));
            }
            if (++bench_frame >= opt.bench_frames) {
                running = false;
            }
        }

        if (!family_play && (reload_status_changed ||
            (clock.fps() > 0.0f && static_cast<std::int64_t>(clock.frame_count()) - last_title_frame_count >= 30))) {
            last_title_frame_count = static_cast<std::int64_t>(clock.frame_count());
            char info[96] = "";
            if (const auto* p = map.province(hovered != 0 ? hovered : selected)) {
                std::snprintf(info, sizeof(info), "province %u (%s, %zu neighbours, %u px)", p->id,
                              hovered != 0 ? "hover" : "selected", p->neighbors.size(), p->area_px);
            }
            char title[320];
            std::snprintf(title, sizeof(title),
                          "Patriarch - spike%s | %.0f fps (%.2f ms) | %zu nodes | %zu labels | mode %s | vsync %s | %s | %s",
                          reload_error ? " | M1 reload error" : "",
                          static_cast<double>(clock.fps()), static_cast<double>(clock.frame_ms()),
                          view->last_node_count(), label_stats.placed, mode_name(view->mode()), renderer->vsync() ? "on" : "off",
                          std::string(renderer->adapter_name()).c_str(), info);
            window.set_title(title);
            if (ui) {
                // The readout is a document of its own (demo_fps.rml): changing text inside demo.rml re-lays out its
                // 1000-row list, a CPU spike of about 12 ms every 30 frames (issue #93).
                if (Rml::ElementDocument* readout = find_demo_readout()) {
                    char text[128];
                    std::snprintf(text, sizeof(text), "%.0f fps, %zu узлов, режим %s", static_cast<double>(clock.fps()),
                                  view->last_node_count(), mode_name(view->mode()));
                    readout->GetElementById("demo-fps")->SetInnerRML(text);
                }
            }
        }

        if (opt.max_frames >= 0 && static_cast<std::int64_t>(clock.frame_count()) >= opt.max_frames) {
            running = false;
        }
    }

    if (save_frame_bench) {
        return save_frame_bench->report(renderer->adapter_name()) ? 0 : 1;
    }
    if (opt.bench && !frame_ms.empty()) {
        // Skip the first frames (shader warm-up, driver caches).
        std::vector<double> steady(frame_ms.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(30, frame_ms.size() / 4)),
                                   frame_ms.end());
        std::printf("bench: %zu frames on '%s' (%ux%u px), map %ux%u, %zu provinces\n", frame_ms.size(),
                    std::string(renderer->adapter_name()).c_str(), static_cast<unsigned>(renderer->size().w),
                    static_cast<unsigned>(renderer->size().h), map.width, map.height, map.province_list.size());
        std::printf("bench: frame ms  p50 %.2f  p95 %.2f  p99 %.2f  max %.2f\n", percentile(steady, 0.50),
                    percentile(steady, 0.95), percentile(steady, 0.99), percentile(steady, 1.0));
        {
            // Frame-time histogram: a spike every N frames shows up as a populated tail bucket.
            constexpr double kEdges[] = {2.0, 4.0, 8.0, 16.6};
            std::size_t buckets[5] = {0, 0, 0, 0, 0};
            for (const double v : steady) {
                std::size_t b = 0;
                while (b < 4 && v >= kEdges[b]) {
                    ++b;
                }
                ++buckets[b];
            }
            std::printf("bench: frame histogram  <2 ms: %zu  2-4: %zu  4-8: %zu  8-16.6: %zu  >=16.6: %zu  (of %zu)\n",
                        buckets[0], buckets[1], buckets[2], buckets[3], buckets[4], steady.size());
        }
        if (!ui_update_ms.empty()) {
            const auto skip = static_cast<std::ptrdiff_t>(std::min<std::size_t>(30, ui_update_ms.size() / 4));
            const auto print_phase = [&](const char* name, const std::vector<double>& v) {
                const std::vector<double> t(v.begin() + skip, v.end());
                std::printf("bench: UI %-12s ms  p50 %.2f  p95 %.2f  p99 %.2f  max %.2f\n", name, percentile(t, 0.50),
                            percentile(t, 0.95), percentile(t, 0.99), percentile(t, 1.0));
            };
            print_phase("list window", ui_rows_ms);
            print_phase("RmlUi update", ui_update_ms);
            print_phase("RmlUi render", ui_render_ms);
            if (std::getenv("PAT_BENCH_OUTLIERS") != nullptr) {
                for (std::size_t i = 0; i < ui_update_ms.size(); ++i) {
                    if (ui_update_ms[i] > 3.0 || ui_render_ms[i] > 3.0) {
                        std::printf("bench: outlier frame %zu  rows %.2f  update %.2f  render %.2f\n", i, ui_rows_ms[i],
                                    ui_update_ms[i], ui_render_ms[i]);
                    }
                }
            }
        }
        if (!gpu_ms.empty()) {
            const std::vector<double> gpu_steady(gpu_ms.begin() + static_cast<std::ptrdiff_t>(gpu_ms.size() / 4), gpu_ms.end());
            std::printf("bench: GPU ms    p50 %.2f  p95 %.2f  p99 %.2f  max %.2f  (%zu samples)\n",
                        percentile(gpu_steady, 0.50), percentile(gpu_steady, 0.95), percentile(gpu_steady, 0.99),
                        percentile(gpu_steady, 1.0), gpu_steady.size());
        }
        std::printf("bench: video memory %.0f MiB (map view added %.0f MiB)\n",
                    static_cast<double>(renderer->gpu_memory_mb()),
                    static_cast<double>(renderer->gpu_memory_mb() - gpu_mb_before));
        report_bench_process_memory("bench");
        std::printf("bench: terrain nodes per frame  min %zu  max %zu\n", min_nodes, max_nodes);
        std::printf("bench: trees per frame  min %zu  max %zu  (forest tiles max %zu)\n",
                    min_trees == ~static_cast<std::size_t>(0) ? 0 : min_trees, max_trees, max_forest_tiles);
        std::printf("bench: settlement buildings per frame  max %zu  (of %zu sites)\n", max_buildings,
                    view->settlement_site_count());
        std::printf("bench: map mode switch (CPU) max %.3f ms\n", max_mode_switch_ms);
        if (runner) {
            std::printf("bench: simulation at speed %d: %lld ticks (days) done, %llu snapshots published\n", opt.sim_speed,
                        static_cast<long long>(runner->ticks_done()), static_cast<unsigned long long>(runner->snapshot_version()));
        }
        if (labels) {
            std::printf("bench: labels placed per frame  min %zu  max %zu (of %zu)\n", label_min, label_max,
                        labels->labels().labels.size());
            if (label_cpu_ms.size() > 8) {
                const std::vector<double> t(label_cpu_ms.begin() + static_cast<std::ptrdiff_t>(label_cpu_ms.size() / 4),
                                            label_cpu_ms.end());
                std::printf("bench: labels CPU ms  p50 %.3f  p95 %.3f  p99 %.3f  max %.3f\n", percentile(t, 0.50),
                            percentile(t, 0.95), percentile(t, 0.99), percentile(t, 1.0));
            }
        }
    }

    PAT_LOG_INFO("spike", "exit after {} frames, {} logic steps", clock.frame_count(), logic_steps);
    if (capturing && opt.lang == "en") {
        // The English frames must not show Russian or [[key]]: every key a window asked for has an English text.
        // An empty key is an element without a text (it prints nothing in either language).
        std::vector<std::string> missing = ui_loc.requested_missing_keys();
        std::erase(missing, std::string());
        for (const std::string& key : missing) {
            PAT_LOG_ERROR("spike", "English text missing for key '{}'", key);
        }
        if (!missing.empty()) {
            return 1;
        }
    }
    if (capturing) {
        if (capture_log_file != nullptr) {
            std::fclose(capture_log_file);
        }
        PAT_LOG_INFO("spike", "capture: {} file(s) saved, {} failed", capture_saved, capture_failed);
        const bool done = capture_index >= capture_tasks.size();
        return capture_failed == 0 && done ? 0 : 1;
    }
    return opt.live_event_smoke || opt.menu_restore_smoke || opt.pause_save_smoke ? 1 : 0;
}
