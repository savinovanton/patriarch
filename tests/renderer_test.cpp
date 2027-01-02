// Renderer tests run on an offscreen target with the WARP software rasterizer, so they work on
// machines (and CI runners) without a GPU or a display.

#include "pat/content/settlement_sites.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/engine/camera.hpp"
#include "pat/engine/forest.hpp"
#include "pat/engine/png_file.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/river_vessels.hpp"
#include "pat/game/capture_path.hpp"
#include "pat/game/season.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/rivers.hpp"
#include "pat/mapdata/vegetation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include "test_files.hpp"

#ifdef _WIN32

namespace {

using pat::engine::Color;
using pat::engine::IRenderer;
using pat::engine::PixelSize;
using pat::engine::Quad;
using pat::engine::RendererDesc;

std::unique_ptr<IRenderer> make_renderer(std::filesystem::path shader_dir = {}, PixelSize size = {64, 64}) {
    RendererDesc desc;
    desc.size = size;
    desc.software = true;
    desc.shader_dir = std::move(shader_dir);
    auto created = pat::engine::create_renderer(desc);
    REQUIRE(created.has_value());
    return std::move(created).value();
}

struct Rgba {
    int r, g, b, a;
};

Rgba pixel(const std::vector<std::uint8_t>& px, int width, int x, int y) {
    const std::size_t i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    return {px[i], px[i + 1], px[i + 2], px[i + 3]};
}

using pat::test::fresh_dir;
using pat::test::read_text;
using pat::test::touch_newer;
using pat::test::write_text;

// Draws one full-target quad of `c` over black and returns the centre pixel.
Rgba draw_fill(IRenderer& r, Color c) {
    REQUIRE(r.begin_frame({0, 0, 0, 1}));
    const Quad q{0, 0, static_cast<float>(r.size().w), static_cast<float>(r.size().h), c};
    r.draw_quads(std::array{q});
    const auto px = r.capture();
    REQUIRE(r.end_frame());
    REQUIRE(px.size() == static_cast<std::size_t>(r.size().w) * static_cast<std::size_t>(r.size().h) * 4);
    return pixel(px, r.size().w, r.size().w / 2, r.size().h / 2);
}

}  // namespace

TEST_CASE("Renderer: interface reports the backend and the target size") {
    auto r = make_renderer();
    CHECK(r->backend_name() == "Direct3D 11");
    CHECK_FALSE(r->adapter_name().empty());
    CHECK(r->size() == PixelSize{64, 64});
    CHECK(r->shader_generation() == 1);
    CHECK_FALSE(r->end_frame());  // An untouched target is not a completed first frame.
}

TEST_CASE("Renderer: clear colour and a coloured quad land on the right pixels") {
    auto r = make_renderer();
    REQUIRE(r->begin_frame({0.0f, 0.0f, 1.0f, 1.0f}));      // blue background
    const Quad q{16, 8, 16, 16, {1.0f, 0.0f, 0.0f, 1.0f}};  // red square: x 16..31, y 8..23
    r->draw_quads(std::array{q});
    const auto px = r->capture();
    CHECK(r->last_frame_stats().draw_calls == 1);
    CHECK(r->last_frame_stats().quads == 1);
    REQUIRE(r->end_frame());
    CHECK_FALSE(r->end_frame());  // Completion is accepted once, never replayed without begin_frame().

    REQUIRE(px.size() == 64u * 64u * 4u);
    const Rgba inside = pixel(px, 64, 20, 12);
    CHECK(inside.r == 255);
    CHECK(inside.g == 0);
    CHECK(inside.b == 0);
    const Rgba outside = pixel(px, 64, 40, 40);
    CHECK(outside.r == 0);
    CHECK(outside.b == 255);
    // Pixel (x=15) is left of the quad, (x=31) is its last column, (x=32) is outside; same for y (top-left
    // origin).
    CHECK(pixel(px, 64, 15, 12).b == 255);
    CHECK(pixel(px, 64, 31, 12).r == 255);
    CHECK(pixel(px, 64, 32, 12).b == 255);
    CHECK(pixel(px, 64, 20, 7).b == 255);
    CHECK(pixel(px, 64, 20, 23).r == 255);
    CHECK(pixel(px, 64, 20, 24).b == 255);
}

TEST_CASE("Renderer: alpha blending and submission order") {
    auto r = make_renderer();
    // 50% white over black is mid grey.
    const Rgba grey = draw_fill(*r, {1.0f, 1.0f, 1.0f, 0.5f});
    CHECK(grey.r >= 126);
    CHECK(grey.r <= 129);

    // Later quads draw over earlier ones.
    REQUIRE(r->begin_frame({0, 0, 0, 1}));
    const std::array<Quad, 2> quads = {Quad{0, 0, 64, 64, {1, 0, 0, 1}}, Quad{0, 0, 64, 64, {0, 1, 0, 1}}};
    r->draw_quads(quads);
    const auto px = r->capture();
    r->end_frame();
    const Rgba top = pixel(px, 64, 10, 10);
    CHECK(top.r == 0);
    CHECK(top.g == 255);
}

TEST_CASE("Renderer: batching more quads than one batch holds") {
    auto r = make_renderer();
    REQUIRE(r->begin_frame({0, 0, 0, 1}));
    std::vector<Quad> quads(20000, Quad{0, 0, 64, 64, {0.0f, 0.0f, 0.0f, 0.0f}});  // invisible
    quads.back() = Quad{0, 0, 64, 64, {1, 1, 0, 1}};
    r->draw_quads(quads);
    CHECK(r->last_frame_stats().quads == 20000);
    CHECK(r->last_frame_stats().draw_calls == 3);  // 8192 + 8192 + 3616
    const auto px = r->capture();
    r->end_frame();
    CHECK(pixel(px, 64, 5, 5).r == 255);
    CHECK(pixel(px, 64, 5, 5).g == 255);
}

TEST_CASE("Renderer: resize rebuilds the target, zero size skips frames") {
    auto r = make_renderer();
    r->resize({32, 16});
    CHECK(r->size() == PixelSize{32, 16});
    CHECK(draw_fill(*r, {1, 0, 0, 1}).r == 255);

    r->resize({0, 0});  // minimized
    CHECK_FALSE(r->begin_frame({0, 0, 0, 1}));
    CHECK_FALSE(r->end_frame());  // A skipped frame cannot release a startup presentation barrier.

    r->resize({48, 48});
    CHECK(draw_fill(*r, {0, 1, 0, 1}).g == 255);
}

TEST_CASE("Renderer: GPU timing and memory queries are sane") {
    auto r = make_renderer();
    CHECK(r->last_gpu_ms() < 0.0f);  // nothing measured yet
    for (int i = 0; i < 20; ++i) {
        REQUIRE(r->begin_frame({0, 0, 0, 1}));
        r->draw_quads(std::array{Quad{0, 0, 64, 64, {1, 0, 0, 1}}});
        r->end_frame();
    }
    // Timestamp queries may be unsupported on a software device; when available the value is finite and
    // small.
    const float gpu = r->last_gpu_ms();
    CHECK(gpu == gpu);  // not NaN
    CHECK(gpu < 1000.0f);
    CHECK(r->gpu_memory_mb() >= 0.0f);
}

TEST_CASE("Renderer: markers and vsync toggles are safe no-ops offscreen") {
    auto r = make_renderer();
    r->set_vsync(false);
    CHECK_FALSE(r->vsync());
    REQUIRE(r->begin_frame({0, 0, 0, 1}));
    r->push_marker("test region");
    r->pop_marker();
    r->end_frame();
}

TEST_CASE("Renderer: shaders hot-reload from disk and bad shaders keep the old one") {
    const auto dir = fresh_dir("patriarch_shader_reload_test");
    const auto shader = dir / "quad.hlsl";
    const std::string original = read_text(std::filesystem::path(PATRIARCH_ENGINE_SHADER_DIR) / "quad.hlsl");
    REQUIRE_FALSE(original.empty());
    write_text(shader, original);

    auto r = make_renderer(dir);
    CHECK(r->shader_generation() == 1);
    CHECK_FALSE(r->reload_shaders_if_changed());  // nothing changed yet
    const Rgba before = draw_fill(*r, {1, 0, 0, 1});
    CHECK(before.r == 255);
    CHECK(before.b == 0);

    // New version swaps the red and blue channels.
    std::string swapped = original;
    const std::string needle = "return input.color;";
    const auto pos = swapped.find(needle);
    REQUIRE(pos != std::string::npos);
    swapped.replace(pos, needle.size(), "return float4(input.color.bgr, input.color.a);");
    write_text(shader, swapped);
    touch_newer(shader);

    CHECK(r->reload_shaders_if_changed());
    CHECK(r->shader_generation() == 2);
    const Rgba after = draw_fill(*r, {1, 0, 0, 1});
    CHECK(after.r == 0);
    CHECK(after.b == 255);

    // A syntax error must not break rendering: the swapped shader stays active.
    write_text(shader, "this is not hlsl");
    touch_newer(shader);
    CHECK_FALSE(r->reload_shaders_if_changed());
    CHECK(r->shader_generation() == 2);
    const Rgba still = draw_fill(*r, {1, 0, 0, 1});
    CHECK(still.b == 255);

    // Fixing the file recovers.
    write_text(shader, original);
    touch_newer(shader);
    CHECK(r->reload_shaders_if_changed());
    CHECK(draw_fill(*r, {1, 0, 0, 1}).r == 255);

    r.reset();
    std::filesystem::remove_all(dir);
}

// ---------------------------------------------------------------- map view (terrain)

namespace {

struct MapFixture {
    pat::mapdata::MapData map;
    std::unique_ptr<IRenderer> renderer;
    std::unique_ptr<pat::engine::IMapView> view;
    pat::engine::OrbitCamera camera;

    MapFixture() : camera(limits_for_small_map()) {
        pat::mapdata::GenParams gp;
        gp.width = 256;
        gp.height = 128;
        gp.province_count = 24;
        gp.seed = 3;
        gp.threads = 2;
        map = pat::mapdata::generate_map(gp);
        renderer = make_renderer({}, {640, 360});
        auto created = renderer->create_map_view(map, {});
        REQUIRE(created.has_value());
        view = std::move(created).value();
        camera.set_focus(128.0f, 64.0f);
        camera.set_distance(260.0f);
    }

    static pat::engine::CameraLimits limits_for_small_map() {
        pat::engine::CameraLimits l;
        l.map_width = 256;
        l.map_height = 128;
        l.min_distance = 10;
        l.max_distance = 500;
        return l;
    }

    pat::engine::MapFrame frame(std::uint16_t hovered = 0, std::uint16_t selected = 0) const {
        pat::engine::MapFrame f;
        f.view_proj = camera.view_projection(640.0f / 360.0f);
        f.eye = camera.eye();
        f.zoom_fraction = camera.zoom_fraction();
        f.hovered = hovered;
        f.selected = selected;
        return f;
    }

    pat::engine::MapFrame overhead(float ground_z, float distance) const {
        const pat::engine::Vec3 target{128.0f, 64.0f, ground_z};
        auto f = frame();
        f.eye = {target.x, target.y, target.z + distance};
        f.view_proj = pat::engine::perspective(0.8f, 640.0f / 360.0f, 1.0f, 10000.0f) *
                      pat::engine::look_at(f.eye, target, {0.0f, 1.0f, 0.0f});
        f.light.shadow_steps = 0;
        f.light.haze = 0.0f;
        return f;
    }

    std::vector<std::uint8_t> render(const pat::engine::MapFrame& f) {
        REQUIRE(renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view->draw(f);
        auto px = renderer->capture();
        renderer->end_frame();
        REQUIRE(px.size() == 640u * 360u * 4u);
        return px;
    }
};

std::size_t differing_pixels(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    std::size_t n = 0;
    for (std::size_t i = 0; i + 3 < a.size(); i += 4) {
        n += (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2]) ? 1U : 0U;
    }
    return n;
}

// Mean channel level (0..255) of an RGBA8 frame.
double mean_level(const std::vector<std::uint8_t>& px) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
        sum += static_cast<std::uint64_t>(px[i]) + px[i + 1] + px[i + 2];
    }
    return static_cast<double>(sum) / static_cast<double>(px.size() / 4 * 3);
}

// Sum of the absolute channel differences of two RGBA8 frames.
std::uint64_t total_difference(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
        for (std::size_t c = 0; c < 3; ++c) {
            sum +=
                static_cast<std::uint64_t>(std::abs(static_cast<int>(a[i + c]) - static_cast<int>(b[i + c])));
        }
    }
    return sum;
}

}  // namespace

TEST_CASE("Map view: draws terrain with water and land, uses a bounded number of nodes") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Owners);
    const auto px = fx.render(fx.frame());
    CHECK(fx.view->last_node_count() > 0);
    CHECK(fx.view->last_node_count() <= 500);

    // The map (continent plus surrounding sea) fills a good part of the frame; the rest is the clear colour.
    std::size_t clear_pixels = 0;
    std::size_t bluish = 0;
    std::size_t other = 0;
    for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
        if (px[i] <= 8 && px[i + 1] <= 8 && px[i + 2] <= 8) {
            ++clear_pixels;
        } else if (px[i + 2] > px[i] && px[i + 2] > px[i + 1]) {
            ++bluish;
        } else {
            ++other;
        }
    }
    CHECK(clear_pixels < 640u * 360u * 3u / 4u);
    CHECK(bluish > 1000);  // sea
    CHECK(other > 1000);   // land
}

TEST_CASE("Map view: switching the map mode recolours without rebuilding geometry") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto terrain = fx.render(fx.frame());
    const std::size_t nodes_terrain = fx.view->last_node_count();

    fx.view->set_mode(pat::engine::MapMode::Owners);
    CHECK(fx.view->mode() == pat::engine::MapMode::Owners);
    const auto owners = fx.render(fx.frame());
    fx.view->set_mode(pat::engine::MapMode::Mood);
    const auto mood = fx.render(fx.frame());
    fx.view->set_mode(pat::engine::MapMode::Random);
    const auto random = fx.render(fx.frame());

    CHECK(fx.view->last_node_count() == nodes_terrain);  // same geometry in every mode
    CHECK(differing_pixels(terrain, owners) > 5000);
    CHECK(differing_pixels(owners, mood) > 5000);
    CHECK(differing_pixels(mood, random) > 5000);
}

TEST_CASE("Map view: cartography desk is opt-in and leaves the map pixels intact") {
    using namespace pat::engine;
    MapFixture fx;
    const auto dir = fresh_dir("patriarch_cartography_desk_test");
    const auto texture = dir / "oak.png";
    std::vector<std::uint8_t> oak(16u * 16u * 4u);
    for (std::size_t i = 0; i < oak.size(); i += 4) {
        oak[i] = 180;
        oak[i + 1] = 100;
        oak[i + 2] = 35;
        oak[i + 3] = 255;
    }
    REQUIRE(write_png_file(texture, 16, 16, oak));
    MapViewDesc desc;
    desc.desk_texture = texture;
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    auto desk = std::move(created).value();
    // Both views share the same camera, map, water and simulated time. Only the background differs.
    for (const MapMode mode : {MapMode::Terrain, MapMode::Owners, MapMode::Mood, MapMode::Random}) {
        fx.view->set_mode(mode);
        desk->set_mode(mode);
        auto frame = fx.frame();
        frame.light.sky = false;
        const auto plain = fx.render(frame);
        fx.view.swap(desk);
        const auto framed = fx.render(frame);
        fx.view.swap(desk);
        CHECK(differing_pixels(plain, framed) > 1000);
        std::size_t unchanged_map = 0;
        std::size_t changed_map = 0;
        for (std::size_t i = 0; i < plain.size(); i += 4) {
            // The existing fixture clears to (0.02,0.02,0.02); every other pixel belongs to the map.
            if (plain[i] != 5 || plain[i + 1] != 5 || plain[i + 2] != 5) {
                changed_map +=
                    (plain[i] != framed[i] || plain[i + 1] != framed[i + 1] || plain[i + 2] != framed[i + 2])
                        ? 1U
                        : 0U;
                ++unchanged_map;
            }
        }
        CHECK(unchanged_map > 1000);
        CHECK(changed_map == 0);
    }
    // In a turned view the sheet crosses both axes of a particle quad. Compare the visible
    // desk against the exact opaque coverage, including near-camera rain that straddles the cut.
    fx.camera.set_yaw(-0.31f);
    fx.camera.set_focus(50.0f, 35.0f);
    fx.view->set_mode(MapMode::Terrain);
    desk->set_mode(MapMode::Terrain);
    auto weather = fx.frame();
    weather.light.sky = false;
    weather.weather_day = pat::sim::Date::from_ymd(1703, 1, 15).days();
    const auto unframed = fx.render(weather);
    fx.view.swap(desk);
    const auto dry = fx.render(weather);
    weather.style.precipitation = 1.0f;
    for (const auto kind : {PrecipitationKind::Snow, PrecipitationKind::Drizzle, PrecipitationKind::Rain}) {
        weather.precipitation_kind = kind;
        const auto wet = fx.render(weather);
        std::size_t wood_pixels = 0;
        std::size_t wet_wood = 0;
        for (std::size_t i = 0; i < dry.size(); i += 4) {
            if (unframed[i] == 5 && unframed[i + 1] == 5 && unframed[i + 2] == 5 &&
                (dry[i] != 5 || dry[i + 1] != 5 || dry[i + 2] != 5)) {
                ++wood_pixels;
                if (dry[i] != wet[i] || dry[i + 1] != wet[i + 1] || dry[i + 2] != wet[i + 2]) {
                    ++wet_wood;
                }
            }
        }
        CHECK(wood_pixels > 1000);
        CHECK(wet_wood == 0);
        CHECK(differing_pixels(wet, dry) > 0);
    }
    fx.view.swap(desk);
    fx.view->set_mode(MapMode::Random);

    // A missing optional image is a safe fallback, including ordinary generated/capture views.
    const auto before = fx.render(fx.frame());
    desc.desk_texture = dir / "absent.jpg";
    auto fallback = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(fallback.has_value());
    fx.view = std::move(fallback).value();
    fx.view->set_mode(MapMode::Random);
    CHECK(fx.render(fx.frame()) == before);
    std::filesystem::remove_all(dir);
}

TEST_CASE("Map view: lighting - sun direction, relief shadows and haze change the picture") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    auto lit = [&](pat::engine::MapLighting light) {
        pat::engine::MapFrame f = fx.frame();
        f.light = light;
        return fx.render(f);
    };
    pat::engine::MapLighting base;
    base.haze = 0.0f;
    base.sun_elevation_deg = 10.0f;  // a low sun casts long shadows even on this gentle map
    pat::engine::MapLighting no_shadows = base;
    no_shadows.shadow_steps = 0;
    const auto with_shadows = lit(base);
    const auto without_shadows = lit(no_shadows);
    CHECK(differing_pixels(with_shadows, without_shadows) > 200);

    // Shadows only darken: no pixel gets brighter when they are switched on.
    std::size_t brighter = 0;
    std::size_t darker = 0;
    for (std::size_t i = 0; i + 3 < with_shadows.size(); i += 4) {
        const int a = with_shadows[i] + with_shadows[i + 1] + with_shadows[i + 2];
        const int b = without_shadows[i] + without_shadows[i + 1] + without_shadows[i + 2];
        brighter += a > b + 3 ? 1U : 0U;
        darker += a + 3 < b ? 1U : 0U;
    }
    CHECK(brighter == 0);
    CHECK(darker > 100);

    // The sun direction and the haze matter.
    pat::engine::MapLighting east = no_shadows;
    east.sun_azimuth_deg = 90.0f;
    CHECK(differing_pixels(without_shadows, lit(east)) > 1000);
    pat::engine::MapLighting hazy = no_shadows;
    hazy.haze = 2.0f;
    CHECK(differing_pixels(without_shadows, lit(hazy)) > 1000);

    // Shadow strength 0 equals no shadows.
    pat::engine::MapLighting weak = base;
    weak.shadow_strength = 0.0f;
    CHECK(differing_pixels(lit(weak), without_shadows) == 0);
}

TEST_CASE("Map view: regional light filters unresolved ridge normals without erasing nearby relief") {
    MapFixture fx;
    std::fill(fx.map.provinces.begin(), fx.map.provinces.end(), std::uint16_t{1});
    fx.map.sea_level = 10000;
    fx.map.water_body.clear();
    fx.map.water_surfaces.clear();
    // Two opposing slopes in every four samples. At eight samples per pixel the light
    // must not catch the same side of each subpixel ridge across the whole overview.
    for (std::size_t i = 0; i < fx.map.heights.size(); ++i) {
        fx.map.heights[i] = i % 4 < 2 ? std::uint16_t{18000} : std::uint16_t{24000};
    }
    auto created = fx.renderer->create_map_view(fx.map, {});
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto sun_contrast = [&](float texels_per_pixel) {
        const float distance = texels_per_pixel * 180.0f / std::tan(0.4f);
        auto f = fx.overhead(fx.view->geometry().world_z(21000.0f), distance);
        f.light.sun_elevation_deg = 30.0f;
        f.light.sun_azimuth_deg = 90.0f;
        const auto east = fx.render(f);
        f.light.sun_azimuth_deg = 270.0f;
        const auto west = fx.render(f);
        int delta = 0;
        for (int y = 176; y < 184; ++y) {
            for (int x = 316; x < 324; ++x) {
                const auto a = pixel(east, 640, x, y);
                const auto b = pixel(west, 640, x, y);
                delta += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
            }
        }
        return static_cast<float>(delta) / (8 * 8 * 3);
    };
    CHECK(sun_contrast(0.5f) > 8.0f);
    CHECK(sun_contrast(8.0f) < 3.0f);
}

TEST_CASE("Map view: art style - off by default, winter palette and grading change the picture") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const pat::engine::MapFrame plain = fx.frame();
    const auto neutral = fx.render(plain);
    CHECK(differing_pixels(neutral, fx.render(plain)) == 0);  // the default style adds nothing and is stable

    pat::engine::MapFrame styled = plain;
    styled.style = pat::engine::winter_style_1703();
    CHECK(differing_pixels(neutral, fx.render(styled)) > 5000);

    // The vignette only darkens, and only towards the edges.
    pat::engine::MapFrame vignette = plain;
    vignette.style.vignette = 1.0f;
    const auto dark = fx.render(vignette);
    std::size_t brighter = 0;
    std::size_t darker = 0;
    for (std::size_t i = 0; i + 3 < neutral.size(); i += 4) {
        const int a = dark[i] + dark[i + 1] + dark[i + 2];
        const int b = neutral[i] + neutral[i + 1] + neutral[i + 2];
        brighter += a > b ? 1U : 0U;
        darker += a + 3 < b ? 1U : 0U;
    }
    CHECK(brighter == 0);
    CHECK(darker > 1000);

    // The map shader knows the real frame size: pixels near the frame edge lose more light than the
    // centre ones (only map pixels count, the clear colour is not vignetted).
    long long centre_loss = 0, edge_loss = 0, centre_n = 0, edge_n = 0;
    for (int y = 0; y < 360; ++y) {
        for (int x = 0; x < 640; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * 640U + static_cast<std::size_t>(x)) * 4U;
            const int lit = neutral[i] + neutral[i + 1] + neutral[i + 2];
            if (lit < 60) {
                continue;
            }
            const long long loss = lit - (dark[i] + dark[i + 1] + dark[i + 2]);
            const bool centre = x >= 224 && x < 416 && y >= 126 && y < 234;
            const bool edge = x < 160 || x >= 480 || y < 90 || y >= 270;
            centre_loss += centre ? loss : 0;
            centre_n += centre ? 1 : 0;
            edge_loss += edge ? loss : 0;
            edge_n += edge ? 1 : 0;
        }
    }
    REQUIRE(centre_n > 500);
    REQUIRE(edge_n > 100);
    CHECK(centre_loss * edge_n * 2 <= edge_loss * centre_n);  // mean centre loss <= half the mean edge loss
    CHECK(edge_loss > 0);
}

TEST_CASE(
    "Map view: the season of the date sets the palette - same date, same frame, summer differs from winter") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto frame_of = [&fx](int month, int day) {
        const pat::game::SeasonLook look = pat::game::season_look(pat::sim::Date::from_ymd(1703, month, day));
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(look.winter, look.autumn);
        f.style.precipitation = 0.0f;  // Compare just the seasonal palette.
        return fx.render(f);
    };
    const auto january = frame_of(1, 1);
    const auto april = frame_of(4, 10);
    const auto july = frame_of(7, 15);
    const auto october = frame_of(10, 5);

    // The frame is a function of the date alone: nothing else (clock, history of the dates) leaks into it.
    CHECK(differing_pixels(january, frame_of(1, 1)) == 0);
    CHECK(differing_pixels(july, frame_of(7, 15)) == 0);
    CHECK(differing_pixels(january, frame_of(1, 1)) == 0);  // also after other dates were drawn in between
    CHECK(differing_pixels(frame_of(1, 15), frame_of(2, 20)) == 0);  // the whole of mid-winter looks the same
    CHECK(differing_pixels(frame_of(6, 1), frame_of(8, 30)) == 0);   // and so does high summer

    // The four seasons are four different pictures; the thaw is in between winter and summer.
    CHECK(differing_pixels(january, july) > 20000);
    CHECK(differing_pixels(january, april) > 5000);
    CHECK(differing_pixels(april, july) > 5000);
    CHECK(differing_pixels(july, october) > 5000);

    // The mean brightness changes smoothly with the date: neighbouring days never jump.
    const auto mean = mean_level;
    double previous = mean(january);
    for (int day = 20; day <= 28; ++day) {  // the thaw of March-April
        const double now = mean(frame_of(3, day));
        CHECK(std::abs(now - previous) < 3.0);
        previous = now;
    }
    CHECK(std::abs(mean(frame_of(3, 14)) - mean(frame_of(3, 15))) < 0.01);  // the thaw starts without a jump
}

TEST_CASE("Map view: painterly details - strokes follow the strength, the season and the wind") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    CHECK(pat::engine::winter_style_1703().painterly > 0.0f);  // the reference look has them
    const auto render = [&fx](float winter, float painterly, float wind_deg = 60.0f, float grade = 1.0f) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(winter, 0.0f);
        f.style.painterly = painterly;
        f.style.wind_azimuth_deg = wind_deg;
        f.style.grade = grade;
        return fx.render(f);
    };
    const auto winter_plain = render(1.0f, 0.0f);
    const auto winter_paint = render(1.0f, 1.0f);
    CHECK(differing_pixels(winter_paint, render(1.0f, 1.0f)) == 0);  // stable
    CHECK(differing_pixels(winter_plain, winter_paint) > 5000);

    // A modulation of the picture, not a repaint: the mean brightness stays where it was.
    CHECK(std::abs(mean_level(winter_plain) - mean_level(winter_paint)) < 4.0);

    // The strength scales the effect: half strength changes the picture less than the full one.
    const std::uint64_t full = total_difference(winter_plain, winter_paint);
    CHECK(total_difference(winter_plain, render(1.0f, 0.5f)) < full);

    // The snow carries the strokes: in summer (bare ground, a light brush) the details change the albedo
    // less. Compared without the grading, whose soft shoulder squeezes the bright snow more than the summer
    // greens.
    const std::uint64_t winter_change =
        total_difference(render(1.0f, 0.0f, 60.0f, 0.0f), render(1.0f, 1.0f, 60.0f, 0.0f));
    const std::uint64_t summer_change =
        total_difference(render(0.0f, 0.0f, 60.0f, 0.0f), render(0.0f, 1.0f, 60.0f, 0.0f));
    CHECK(summer_change < winter_change);

    // The strokes run along the wind: another wind gives another pattern.
    CHECK(differing_pixels(winter_paint, render(1.0f, 1.0f, 150.0f)) > 2000);
}

TEST_CASE("Map view: capture depth of field softens the distance independently of the brush") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_distance(45.0f);
    fx.camera.set_tilt_bias(-0.5f);  // oblique view leaves a band of terrain behind the focus
    pat::engine::MapFrame frame = fx.frame();
    frame.style.winter = 1.0f;
    frame.time_s = 1.25f;
    CHECK(pat::engine::winter_style_1703().capture_dof == 0.0f);
    const auto clear = fx.render(frame);

    frame.style.capture_dof = 1.0f;
    const auto soft = fx.render(frame);
    CHECK(differing_pixels(clear, soft) > 0);
    // The bottom quarter lies in front of the focus.
    constexpr auto foreground = 640 * 270 * 4;
    CHECK(std::equal(clear.begin() + foreground, clear.end(), soft.begin() + foreground));

    frame.style.painterly = 1.0f;
    const auto paint_soft = fx.render(frame);
    frame.style.capture_dof = 0.0f;
    const auto paint_clear = fx.render(frame);
    CHECK(differing_pixels(clear, paint_clear) > 0);
    CHECK(differing_pixels(paint_clear, paint_soft) > 0);
    frame.style.painterly = 0.0f;
    frame.style.capture_dof = 2.0f;
    CHECK(differing_pixels(soft, fx.render(frame)) == 0);  // clamped and stable across intervening frames
}

TEST_CASE("Map view: farmland strips - only up close, by strength and season, faint under snow") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    CHECK(pat::engine::winter_style_1703().farmland > 0.0f);  // the reference look has them
    const auto render = [&fx](float winter, float autumn, float farmland) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(winter, autumn);
        f.style.farmland = farmland;
        f.style.grade = 0.0f;  // compare albedo changes without the soft shoulder of the grading
        return fx.render(f);
    };

    // From afar (about 1.2 texels per pixel) the fields have faded almost away.
    fx.camera.set_distance(500.0f);
    const std::uint64_t far_change = total_difference(render(0.0f, 0.0f, 0.0f), render(0.0f, 0.0f, 1.0f));

    fx.camera.set_distance(40.0f);  // up close: about 0.1 texels per pixel
    const auto summer_plain = render(0.0f, 0.0f, 0.0f);
    const auto summer_fields = render(0.0f, 0.0f, 1.0f);
    CHECK(differing_pixels(summer_fields, render(0.0f, 0.0f, 1.0f)) == 0);  // stable
    const std::size_t summer_px = differing_pixels(summer_plain, summer_fields);
    CHECK(summer_px > 2000);
    CHECK(summer_px < 640U * 360U * 3U / 4U);  // fields on a share of the plains, not everywhere

    // The strength scales the effect.
    const std::uint64_t full = total_difference(summer_plain, summer_fields);
    CHECK(total_difference(summer_plain, render(0.0f, 0.0f, 0.5f)) < full);
    CHECK(far_change * 4 < full);

    // Autumn fields (stubble, ploughland) are another picture than the summer crops.
    CHECK(differing_pixels(render(0.0f, 1.0f, 1.0f), summer_fields) > 2000);

    // Under the snow only a faint trace of the furrows shows: much less change than in summer.
    const std::uint64_t winter_change = total_difference(render(1.0f, 0.0f, 0.0f), render(1.0f, 0.0f, 1.0f));
    CHECK(winter_change > 0);
    CHECK(winter_change * 3 < full);
}

TEST_CASE("Map view: rivers - ribbons only with the style, a thin share of the frame, frozen in winter") {
    MapFixture fx;
    const std::vector<pat::mapdata::River> rivers = pat::mapdata::trace_rivers(fx.map);
    REQUIRE_FALSE(rivers.empty());
    pat::engine::MapViewDesc desc;
    desc.rivers = rivers;
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    std::unique_ptr<pat::engine::IMapView> with_rivers = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    with_rivers->set_mode(pat::engine::MapMode::Terrain);
    CHECK(pat::engine::winter_style_1703().rivers > 0.0f);  // the reference look has them
    CHECK(pat::engine::MapStyle{}.rivers == 0.0f);

    const auto render = [&fx](pat::engine::IMapView& view, float winter, float strength) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(winter, 0.0f);
        f.style.birds = 0.0f;
        f.style.rivers = strength;
        f.style.vessels = 0.0f;
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view.draw(f);
        auto px = fx.renderer->capture();
        fx.renderer->end_frame();
        return px;
    };
    fx.camera.set_distance(120.0f);
    const auto plain = render(*fx.view, 0.0f, 1.0f);
    CHECK(differing_pixels(plain, render(*with_rivers, 0.0f, 0.0f)) == 0);  // off: the frame is untouched
    const auto summer = render(*with_rivers, 0.0f, 1.0f);
    CHECK(differing_pixels(summer, render(*with_rivers, 0.0f, 1.0f)) == 0);  // stable
    const std::size_t river_px = differing_pixels(plain, summer);
    CHECK(river_px > 300);
    CHECK(river_px < 640U * 360U / 5U);  // lines, not areas
    CHECK(total_difference(plain, render(*with_rivers, 0.0f, 0.5f)) < total_difference(plain, summer));

    // Winter ice is another colour than the open summer water, on the same ribbons.
    const auto winter_plain = render(*fx.view, 1.0f, 1.0f);
    const auto winter = render(*with_rivers, 1.0f, 1.0f);
    CHECK(differing_pixels(winter_plain, winter) > 300);
    CHECK(total_difference(winter_plain, winter) != total_difference(plain, summer));
}

TEST_CASE("Map view: river vessels - capture moves and wraps them, winter or water hides them") {
    MapFixture fx;
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    using pat::mapdata::River;
    const std::array rivers = {River{1, 27, "volga", {{83 * 16, 64 * 16, 27}, {173 * 16, 64 * 16, 27}}},
                               River{2, 8, "small", {{83 * 16, 67 * 16, 8}, {173 * 16, 67 * 16, 8}}}};
    pat::engine::MapViewDesc desc;
    desc.rivers = rivers;
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_distance(32.0f);
    fx.camera.set_focus_height(fx.view->geometry().world_z(20000));
    CHECK(pat::engine::MapStyle{}.vessels == 0.0f);
    CHECK(pat::engine::seasonal_style(0.0f, 0.0f).vessels == 1.0f);

    auto frame = fx.frame();
    frame.style.rivers = 1.0f;
    struct ChangedPixel {
        std::size_t index;
        std::array<std::uint8_t, 4> color;
        bool operator==(const ChangedPixel&) const = default;
    };
    const auto changes = [&] {
        frame.style.vessels = 0.0f;
        const auto water = fx.render(frame);
        frame.style.vessels = 1.0f;
        const auto traffic = fx.render(frame);
        std::vector<ChangedPixel> changed;
        for (std::size_t p = 0; p < water.size(); p += 4) {
            if (!std::equal(water.begin() + p, water.begin() + p + 4, traffic.begin() + p)) {
                changed.push_back({p / 4, {traffic[p], traffic[p + 1], traffic[p + 2], traffic[p + 3]}});
            }
        }
        return changed;
    };
    const auto summer = changes();
    CHECK(summer.size() > 5);
    frame.time_s = 5.0f;
    const auto later = changes();
    CHECK(later.size() > 5);
    CHECK_FALSE(std::ranges::equal(summer, later, {}, &ChangedPixel::index, &ChangedPixel::index));
    frame.time_s = 0.0f;
    CHECK(summer == changes());
    frame.style.winter = 1.0f;
    CHECK(changes().empty());
    frame.style.winter = 0.0f;
    frame.style.rivers = 0.0f;
    CHECK(changes().empty());

    // Isolate one vessel on a straight reach with both ends in the same close-up.
    const std::array wrap_rivers = {
        River{1, 27, "volga", {{122 * 16, 64 * 16, 27}, {134 * 16, 64 * 16, 27}}}};
    const auto layout =
        pat::engine::layout_river_vessels(pat::engine::build_river_mesh(wrap_rivers), wrap_rivers);
    REQUIRE(layout.sites.size() == 1);
    const auto& site = layout.sites.front();
    const auto& first = layout.points[site.first];
    const auto& last = layout.points[site.last];
    const float period = (last.along - first.along) / site.speed;
    pat::engine::MapViewDesc wrap_desc;
    wrap_desc.rivers = wrap_rivers;
    auto wrap_view = fx.renderer->create_map_view(fx.map, wrap_desc);
    REQUIRE(wrap_view.has_value());
    fx.view = std::move(wrap_view).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto coverage_frame = frame;
    fx.camera.set_distance(10.0f);
    frame = fx.frame();
    frame.style.rivers = 1.0f;
    for (const auto& end : {first, last}) {
        const auto clip = pat::engine::transform_point(frame.view_proj, {end.x, end.y, fx.camera.focus().z});
        REQUIRE(std::abs(clip.x) < 0.9f);
        REQUIRE(std::abs(clip.y) < 0.9f);
        REQUIRE(clip.z > 0.0f);
        REQUIRE(clip.z < 1.0f);
    }
    const auto at_phase = [&](float phase) {
        frame.time_s = (phase - site.phase) * period;
        return changes();
    };
    const auto downstream = at_phase(0.90f);
    CHECK(downstream.size() > 5);
    // Sample on each side as well: clearance alone collapses the model at the exact endpoint.
    CHECK(at_phase(0.99f).size() <= 1);
    CHECK(at_phase(1.0f).empty());
    CHECK(at_phase(1.01f).size() <= 1);
    const auto upstream = at_phase(1.10f);
    CHECK(upstream.size() > 5);
    CHECK_FALSE(std::ranges::equal(upstream, downstream, {}, &ChangedPixel::index, &ChangedPixel::index));
    CHECK(downstream == at_phase(0.90f));

    fx.map.water_body.assign(fx.map.pixel_count(), 1);
    fx.map.water_surfaces = {{true, 20000}};
    auto submerged = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(submerged.has_value());
    fx.view = std::move(submerged).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    frame = coverage_frame;
    frame.style.rivers = 1.0f;
    CHECK(changes().empty());
}

TEST_CASE("Map view: roads - off preserves pixels, four seasons, fade and no water coverage") {
    MapFixture fx;
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    std::fill(fx.map.materials.begin(),
              fx.map.materials.end(),
              static_cast<std::uint8_t>(pat::mapdata::Material::Plains));
    pat::mapdata::RoadPolyline road;
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    for (std::uint16_t x = 108; x <= 148; ++x) {
        road.points.push_back({x, 64});
    }
    auto plain = fx.renderer->create_map_view(fx.map, {});
    REQUIRE(plain.has_value());
    pat::engine::MapViewDesc desc;
    desc.roads = std::span(&road, 1);
    auto routed = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(routed.has_value());
    auto trail = road;
    trail.connection.kind = pat::mapdata::RoadKind::Trail;
    auto trail_desc = desc;
    trail_desc.roads = std::span(&trail, 1);
    auto footpath = fx.renderer->create_map_view(fx.map, trail_desc);
    REQUIRE(footpath.has_value());
    plain.value()->set_mode(pat::engine::MapMode::Terrain);
    routed.value()->set_mode(pat::engine::MapMode::Terrain);
    footpath.value()->set_mode(pat::engine::MapMode::Terrain);
    CHECK(pat::engine::MapStyle{}.roads == 0.0f);
    CHECK(pat::engine::winter_style_1703().roads == 1.0f);
    const auto render = [&](pat::engine::IMapView& view, float winter, float autumn, float strength) {
        auto frame = fx.frame();
        frame.style.winter = winter;
        frame.style.autumn = autumn;
        frame.style.roads = strength;
        frame.style.road_traffic = 0.0f;
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view.draw(frame);
        auto pixels = fx.renderer->capture();
        fx.renderer->end_frame();
        return pixels;
    };
    fx.camera.set_distance(65.0f);
    const auto bare = render(*plain.value(), 0, 0, 0);
    CHECK(differing_pixels(bare, render(*routed.value(), 0, 0, 0)) == 0);
    const auto summer = render(*routed.value(), 0, 0, 1);
    CHECK(differing_pixels(summer, render(*routed.value(), 0, 0, 1)) == 0);
    const auto near_difference = total_difference(bare, summer);
    CHECK(near_difference > 0);
    const auto near_path = total_difference(bare, render(*footpath.value(), 0, 0, 1));
    CHECK(near_path > 0);
    CHECK(near_path < near_difference);
    CHECK(total_difference(bare, render(*routed.value(), 0, 0, 0.5f)) < near_difference);
    std::vector<std::uint64_t> seasons;
    for (const auto& look : std::array<std::array<float, 2>, 4>{{{1, 0}, {0.4f, 0}, {0, 0}, {0, 1}}}) {
        const auto difference = total_difference(render(*plain.value(), look[0], look[1], 0),
                                                 render(*routed.value(), look[0], look[1], 1));
        CHECK(difference > 0);
        seasons.push_back(difference);
    }
    CHECK(seasons[0] != seasons[1]);
    CHECK(seasons[1] != seasons[2]);
    CHECK(seasons[2] != seasons[3]);
    // At county scale the highway remains readable, but the path no longer draws a hairline.
    fx.camera.set_distance(325.0f);
    const auto counties = render(*plain.value(), 0, 0, 0);
    CHECK(total_difference(counties, render(*routed.value(), 0, 0, 1)) > 0);
    CHECK(total_difference(counties, render(*footpath.value(), 0, 0, 1)) == 0);
    fx.camera.set_distance(500.0f);
    CHECK(total_difference(render(*plain.value(), 0, 0, 0), render(*routed.value(), 0, 0, 1)) <
          near_difference);
    // The mask is authoritative even when water lies above sea level.
    fx.map.water_body.assign(fx.map.pixel_count(), 1);
    fx.map.water_surfaces = {{true, 20000}};
    auto water_plain = fx.renderer->create_map_view(fx.map, {});
    auto water_roads = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(water_plain.has_value());
    REQUIRE(water_roads.has_value());
    fx.camera.set_distance(65.0f);
    CHECK(differing_pixels(render(*water_plain.value(), 0, 0, 0), render(*water_roads.value(), 0, 0, 1)) ==
          0);
}

TEST_CASE("Map view: road crossings - a local mark in summer and winter, hidden with roads or rivers") {
    MapFixture fx;
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    const std::array rivers = {
        pat::mapdata::River{1, 6, "ford", {{128 * 16 + 8, 34 * 16, 6}, {128 * 16 + 8, 94 * 16, 6}}}};
    pat::mapdata::RoadPolyline road;
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    for (std::uint16_t x = 113; x <= 143; ++x) {
        road.points.push_back({x, 64});
    }
    road.fords = {15};
    pat::engine::MapViewDesc desc;
    desc.rivers = rivers;
    desc.roads = std::span(&road, 1);
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_focus(128.5f, 64.5f);
    fx.camera.set_focus_height(fx.view->geometry().world_z(20000));
    fx.camera.set_distance(32.0f);

    const auto render = [&fx](float winter, float crossings, float roads, float river) {
        auto frame = fx.frame();
        frame.style.winter = winter;
        frame.style.road_crossings = crossings;
        frame.style.roads = roads;
        frame.style.rivers = river;
        return fx.render(frame);
    };
    for (const float winter : {0.0f, 1.0f}) {
        CAPTURE(winter);
        const auto bare = render(winter, 0.0f, 1.0f, 1.0f);
        const auto marked = render(winter, 1.0f, 1.0f, 1.0f);
        const auto changed = differing_pixels(bare, marked);
        CHECK(changed > 10);
        CHECK(changed < 640U * 360U / 100U);
        // Only the annotated ford near the camera focus may change.
        bool outside_unchanged = true;
        for (int y = 0; y < 360; ++y) {
            const auto row = static_cast<std::size_t>(y) * 640U * 4U;
            const auto begin = bare.begin() + row;
            const auto other = marked.begin() + row;
            if (y < 132 || y >= 228) {
                outside_unchanged &= std::equal(begin, begin + 640 * 4, other);
            } else {
                outside_unchanged &= std::equal(begin, begin + 272 * 4, other);
                outside_unchanged &= std::equal(begin + 368 * 4, begin + 640 * 4, other + 368 * 4);
            }
        }
        CHECK(outside_unchanged);
        CHECK(differing_pixels(render(winter, 0.0f, 0.0f, 1.0f), render(winter, 1.0f, 0.0f, 1.0f)) == 0);
        CHECK(differing_pixels(render(winter, 0.0f, 1.0f, 0.0f), render(winter, 1.0f, 1.0f, 0.0f)) == 0);
    }
}

TEST_CASE("Map view: road traffic - independently switches off, moves, and uses a sleigh in winter") {
    MapFixture fx;
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    std::fill(fx.map.materials.begin(),
              fx.map.materials.end(),
              static_cast<std::uint8_t>(pat::mapdata::Material::Plains));
    pat::mapdata::RoadPolyline road;
    road.connection = {1, 2, {108, 64}, {148, 64}, pat::mapdata::RoadKind::Tract};
    for (std::uint16_t x = 108; x <= 148; ++x) {
        road.points.push_back({x, 64});
    }
    // Two forts on the tract leave exactly one traffic site, the cart that becomes a sleigh.
    using pat::mapdata::SettlementRank;
    using pat::mapdata::SettlementSite;
    const std::array settlements = {SettlementSite{108.5f, 64.5f, 1, SettlementRank::Ostrog, 1},
                                    SettlementSite{148.5f, 64.5f, 2, SettlementRank::Ostrog, 2}};
    pat::engine::MapViewDesc desc;
    desc.roads = std::span(&road, 1);
    desc.settlements = settlements;
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_focus(128.5f, 64.5f);
    fx.camera.set_focus_height(fx.view->geometry().world_z(20000));
    fx.camera.set_distance(32.0f);

    const auto render = [&fx](float time, float winter, float traffic, float roads = 1.0f) {
        auto frame = fx.frame();
        frame.time_s = time;
        frame.style.winter = winter;
        frame.style.road_traffic = traffic;
        frame.style.roads = roads;
        return fx.render(frame);
    };
    const auto bare = render(0.0f, 0.0f, 0.0f);
    const auto moving = render(0.0f, 0.0f, 1.0f);
    CHECK(differing_pixels(bare, moving) > 5);
    const auto later = render(8.0f, 0.0f, 1.0f);
    CHECK(differing_pixels(moving, later) > 5);
    CHECK(differing_pixels(bare, render(8.0f, 0.0f, 0.0f)) == 0);
    CHECK(differing_pixels(moving, render(0.0f, 0.0f, 1.0f)) == 0);
    CHECK(differing_pixels(render(0.0f, 0.0f, 0.0f, 0.0f), render(0.0f, 0.0f, 1.0f, 0.0f)) == 0);

    // A one-ULP season step across the sleigh threshold leaves the road look essentially the same.
    constexpr float sleigh_threshold = 0.72f;
    const float just_below = std::nextafter(sleigh_threshold, 0.0f);
    const auto without_cart = render(0.0f, just_below, 0.0f);
    const auto cart = render(0.0f, just_below, 1.0f);
    const auto without_sleigh = render(0.0f, sleigh_threshold, 0.0f);
    const auto sleigh = render(0.0f, sleigh_threshold, 1.0f);
    CHECK(differing_pixels(without_cart, cart) > 5);
    CHECK(differing_pixels(without_sleigh, sleigh) > 5);
    CHECK(differing_pixels(cart, sleigh) > differing_pixels(without_cart, without_sleigh) + 5);
}

TEST_CASE("Map view: forest - trees near the camera, the forest colour further away, only with a vegetation "
          "layer") {
    MapFixture fx;
    pat::mapdata::MapData wooded = fx.map;
    wooded.vegetation = pat::mapdata::generate_vegetation(wooded);
    auto created = fx.renderer->create_map_view(wooded, {});
    REQUIRE(created.has_value());
    std::unique_ptr<pat::engine::IMapView> forest = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    forest->set_mode(pat::engine::MapMode::Terrain);
    CHECK(pat::engine::winter_style_1703().forest > 0.0f);  // the reference look has it
    CHECK(pat::engine::MapStyle{}.forest == 0.0f);

    const auto render = [&fx](pat::engine::IMapView& view,
                              float winter,
                              float strength,
                              float canopy = 0.0f,
                              float range = 1.0f) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(winter, 0.0f);
        f.style.farmland = 0.0f;  // the fields take the farmland density of the layer: not part of this test
        f.style.forest = strength;
        f.style.far_forest = canopy;
        f.style.forest_range = range;
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view.draw(f);
        auto px = fx.renderer->capture();
        fx.renderer->end_frame();
        return px;
    };

    fx.camera.set_distance(30.0f);
    const auto plain = render(*fx.view, 0.0f, 1.0f);
    CHECK(fx.view->last_forest_tile_count() == 0);                     // no layer, no forest
    CHECK(differing_pixels(plain, render(*forest, 0.0f, 0.0f)) == 0);  // off: the frame is untouched
    CHECK(forest->last_forest_tile_count() == 0);
    const auto summer = render(*forest, 0.0f, 1.0f);
    CHECK(forest->last_forest_tile_count() > 0);
    CHECK(differing_pixels(summer, render(*forest, 0.0f, 1.0f)) == 0);  // the same trees in every frame
    CHECK(differing_pixels(plain, summer) > 640U * 360U / 20U);
    for (int i = 0; i < 4; ++i) {
        (void)render(*forest, 0.0f, 1.0f);  // the tree count is read back a few frames late
    }
    CHECK(forest->last_tree_count() > 100);
    CHECK(forest->last_tree_count() <= forest->last_forest_tile_count() * pat::engine::kMaxTreesPerTile);

    // Range changes placement even with an unchanged camera and the same map.
    const auto reduced = render(*forest, 0.0f, 1.0f, 0.0f, 0.35f);
    CHECK(forest->last_forest_tile_count() > 0);
    CHECK(differing_pixels(summer, reduced) > 1000);
    CHECK(differing_pixels(reduced, render(*forest, 0.0f, 1.0f, 0.0f, 0.35f)) == 0);

    // Winter: snow on the conifers, bare birches, snow between the trees.
    const auto winter = render(*forest, 1.0f, 1.0f);
    CHECK(total_difference(render(*fx.view, 1.0f, 1.0f), winter) > 0);
    CHECK(total_difference(summer, winter) > total_difference(plain, summer) / 4);

    // Far away no trees are drawn, but the forest is still there as a colour.
    fx.camera.set_distance(480.0f);
    const auto far_plain = render(*fx.view, 0.0f, 1.0f);
    const auto far_forest = render(*forest, 0.0f, 1.0f);
    CHECK(forest->last_forest_tile_count() == 0);
    CHECK(differing_pixels(far_plain, far_forest) > 1000);

    CHECK(pat::engine::MapStyle{}.far_forest == 0.0f);
    CHECK(pat::engine::winter_style_1703().far_forest == 1.0f);
    CHECK(differing_pixels(far_plain, render(*fx.view, 0.0f, 1.0f, 1.0f)) == 0);
    CHECK(differing_pixels(far_plain, render(*forest, 0.0f, 0.0f, 1.0f)) == 0);
    const auto canopy = render(*forest, 0.0f, 1.0f, 1.0f);
    CHECK(differing_pixels(far_forest, canopy) > 100);
    CHECK(differing_pixels(canopy, render(*forest, 0.0f, 1.0f, 1.0f)) == 0);

    // Even an inconsistent vegetation layer full of trees must leave inland water at its mirror.
    wooded.water_body.assign(wooded.pixel_count(), 1);
    wooded.water_surfaces = {{true, 20000}};
    auto& conifers = wooded.vegetation.density[static_cast<std::size_t>(pat::mapdata::Vegetation::Conifer)];
    std::fill(conifers.begin(), conifers.end(), std::uint8_t{255});
    auto flooded = fx.renderer->create_map_view(wooded, {});
    REQUIRE(flooded.has_value());
    CHECK(differing_pixels(render(*flooded.value(), 0.0f, 1.0f),
                           render(*flooded.value(), 0.0f, 1.0f, 1.0f)) == 0);
}

TEST_CASE("Map view: broad canopy reaches top-down views before instance fade and preserves close detail") {
    MapFixture fx;
    std::fill(fx.map.provinces.begin(), fx.map.provinces.end(), std::uint16_t{1});
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    fx.map.water_body.clear();
    fx.map.water_surfaces.clear();
    fx.map.vegetation = pat::mapdata::generate_vegetation(fx.map);
    for (auto& density : fx.map.vegetation.density) {
        std::fill(density.begin(), density.end(), std::uint8_t{0});
    }
    auto& conifers = fx.map.vegetation.density[static_cast<std::size_t>(pat::mapdata::Vegetation::Conifer)];
    std::fill(conifers.begin(), conifers.end(), std::uint8_t{255});
    auto created = fx.renderer->create_map_view(fx.map, {});
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const float ground_z = fx.view->geometry().world_z(20000.0f);
    const auto frame = [&](float distance, float canopy) {
        auto f = fx.overhead(ground_z, distance);
        f.style.forest = 1.0f;
        f.style.far_forest = canopy;
        return f;
    };
    const auto before_handoff = frame(70.0f, 0.0f);
    const auto range =
        pat::engine::forest_range(pat::engine::pixels_per_unit(before_handoff.view_proj, 360.0f), 1.0f);
    // The central 32x32 pixels are less than 71 texels from the eye. The old distance-only
    // canopy contributes nothing there: this specifically catches an unreachable top-down layer.
    REQUIRE(range.fade > 71.0f);
    const auto flat = fx.render(before_handoff);
    const auto groups = fx.render(frame(70.0f, 1.0f));
    std::size_t changed = 0;
    for (std::size_t y = 164; y < 196; ++y) {
        for (std::size_t x = 304; x < 336; ++x) {
            const auto i = (y * 640 + x) * 4;
            changed += (flat[i] != groups[i] || flat[i + 1] != groups[i + 1] || flat[i + 2] != groups[i + 2])
                           ? 1U
                           : 0U;
        }
    }
    CHECK(changed > 10);
    CHECK(groups == fx.render(frame(70.0f, 1.0f)));
    // At close scale neither the original distance handoff nor the new footprint handoff is active.
    CHECK(fx.render(frame(30.0f, 0.0f)) == fx.render(frame(30.0f, 1.0f)));
    // Moving away and returning must not reseed or retain any temporal state.
    (void)fx.render(frame(200.0f, 1.0f));
    CHECK(groups == fx.render(frame(70.0f, 1.0f)));

    // Even the strongest political wash must retain crown-sized highlights and shaded gaps.
    // Use one uniform province: a colour boundary must not satisfy this check.
    fx.view->set_mode(pat::engine::MapMode::Owners);
    auto political = frame(200.0f, 0.0f);
    political.zoom_fraction = 1.0f;
    const auto wash = fx.render(political);
    political.style.far_forest = 1.0f;
    const auto grove = fx.render(political);
    std::size_t lights = 0;
    std::size_t gaps = 0;
    for (std::size_t y = 140; y < 220; ++y) {
        for (std::size_t x = 246; x < 394; ++x) {
            const auto green = (y * 640 + x) * 4 + 1;
            const int delta = static_cast<int>(grove[green]) - wash[green];
            lights += delta > 6 ? 1U : 0U;
            gaps += delta < -12 ? 1U : 0U;
        }
    }
    CHECK(lights > 50);
    CHECK(gaps > 300);
    CHECK(grove == fx.render(political));
}

TEST_CASE("Map view: cloud banks brighten patches above land and leave the close camera clear") {
    using namespace pat::engine;
    MapFixture fx;
    fx.view->set_mode(MapMode::Terrain);
    // Without direct light a cast shadow cannot change the image. Isolate the visible
    // layer and check that a low camera never intersects it, even with clouds enabled.
    auto frame = fx.frame();
    frame.light.sun_intensity = 0.0f;
    frame.light.sun_elevation_deg = 52.0f;
    frame.light.shadow_steps = 0;
    frame.light.haze = 0.0f;
    frame.time_s = 18.0f;
    const auto bare = fx.render(frame);
    frame.style.clouds = 1.0f;
    const auto above = fx.render(frame);
    std::size_t illuminated = 0;
    std::size_t exterior = 0;
    std::size_t spill = 0;
    for (std::size_t i = 0; i < above.size(); i += 4) {
        const auto lift = static_cast<int>(above[i + 2]) - bare[i + 2];
        if (bare[i] == 5 && bare[i + 1] == 5 && bare[i + 2] == 5) {
            ++exterior;
            spill += (lift != 0 || above[i] != 5 || above[i + 1] != 5) ? 1u : 0u;
        } else if (lift > 3) {
            ++illuminated;
        }
    }
    CHECK(exterior > 1000);
    CHECK(spill == 0);
    CHECK(illuminated > 500);
    CHECK(illuminated < (640u * 360u - exterior) / 2);
    frame.time_s += 5.0f;
    CHECK(differing_pixels(above, fx.render(frame)) > 500);
    frame.time_s -= 5.0f;
    CHECK(above == fx.render(frame));
    frame.light.sun_elevation_deg = -5.0f;
    const auto night = fx.render(frame);
    frame.style.clouds = 0.0f;
    CHECK(night == fx.render(frame));
    fx.camera.set_distance(32.0f);
    frame = fx.frame();
    frame.light.sun_intensity = 0.0f;
    const auto close = fx.render(frame);
    frame.style.clouds = 1.0f;
    CHECK(close == fx.render(frame));
}

TEST_CASE("Map view: tree wind and cloud shadows follow only the capture frame time") {
    MapFixture fx;
    // Keep moving waves out of the comparison and put visible trees over flat land.
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    fx.map.vegetation = pat::mapdata::generate_vegetation(fx.map);
    auto& conifers = fx.map.vegetation.density[static_cast<std::size_t>(pat::mapdata::Vegetation::Conifer)];
    std::fill(conifers.begin(), conifers.end(), std::uint8_t{255});
    auto wooded = fx.renderer->create_map_view(fx.map, {});
    REQUIRE(wooded.has_value());
    fx.view = std::move(wooded).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_distance(32.0f);

    const auto schedule = pat::game::FrameSchedule::make(24, 8.0f);
    auto frame = fx.frame();
    CHECK(frame.style.wind == 0.0f);
    CHECK(frame.style.clouds == 0.0f);
    CHECK(pat::engine::winter_style_1703().wind == 1.0f);
    CHECK(pat::engine::winter_style_1703().clouds == 1.0f);
    frame.style.forest = 1.0f;
    frame.light.shadow_steps = 0;
    const auto render = [&](int index, float wind, float clouds) {
        frame.time_s = schedule.time_s(index);
        frame.style.wind = wind;
        frame.style.clouds = clouds;
        return fx.render(frame);
    };

    const auto still = render(18, 0.0f, 0.0f);
    REQUIRE(fx.view->last_forest_tile_count() > 0);
    CHECK(still == render(174, 0.0f, 0.0f));

    const auto wind = render(18, 1.0f, 0.0f);
    CHECK(differing_pixels(still, wind) > 20);
    CHECK(differing_pixels(wind, render(174, 1.0f, 0.0f)) > 20);
    CHECK(wind == render(18, 1.0f, 0.0f));

    const auto clouds = render(18, 0.0f, 1.0f);
    CHECK(differing_pixels(still, clouds) > 500);
    CHECK(differing_pixels(clouds, render(174, 0.0f, 1.0f)) > 500);
    CHECK(clouds == render(18, 0.0f, 1.0f));
    CHECK(still == render(18, 0.0f, 0.0f));
}

TEST_CASE("Map view: smoke and mist in play and fixed-time capture") {
    MapFixture fx;
    pat::content::SettlementInputs inputs;
    inputs.capital = "p0001";
    const std::vector<pat::mapdata::SettlementSite> sites =
        pat::content::build_settlement_sites(fx.map, inputs);
    REQUIRE_FALSE(sites.empty());
    const auto make_towns = [&fx, &sites](std::span<const pat::mapdata::River> rivers) {
        pat::engine::MapViewDesc desc;
        desc.settlements = sites;
        desc.rivers = rivers;
        auto created = fx.renderer->create_map_view(fx.map, desc);
        REQUIRE(created.has_value());
        auto view = std::move(created).value();
        view->set_mode(pat::engine::MapMode::Terrain);
        return view;
    };
    auto towns = make_towns({});
    CHECK(pat::engine::winter_style_1703().smoke > 0.0f);
    CHECK(pat::engine::winter_style_1703().mist > 0.0f);
    CHECK(pat::engine::MapStyle{}.smoke == 0.0f);
    CHECK(pat::engine::MapStyle{}.mist == 0.0f);

    const auto render = [&fx, &towns](float smoke, float mist, float time, bool capture_mode = false) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(1.0f, 0.0f);
        f.style.forest = 0.0f;
        f.style.farmland = 0.0f;
        f.style.clouds = 0.0f;
        f.style.birds = 0.0f;
        if (capture_mode) {
            f.style.rivers = 0.0f;
        }
        f.style.smoke = smoke;
        f.style.mist = mist;
        f.style.precipitation = 0.0f;
        f.time_s = time;
        f.capture_mode = capture_mode;
        f.light.sun_elevation_deg = 8.0f;
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        towns->draw(f);
        auto px = fx.renderer->capture();
        fx.renderer->end_frame();
        REQUIRE(px.size() == 640U * 360U * 4U);
        return px;
    };
    fx.camera.set_focus(sites[0].x, sites[0].y);
    fx.camera.set_distance(14.0f);
    const auto none = render(0.0f, 0.0f, 3.0f);
    const auto smoke = render(1.0f, 0.0f, 3.0f);
    CHECK(differing_pixels(none, smoke) > 20);
    // In play the atomic append can change the blend order between draws.
    CHECK(differing_pixels(none, render(1.0f, 0.0f, 3.0f)) > 20);
    CHECK(differing_pixels(smoke, render(1.0f, 0.0f, 4.7f)) > 0);
    CHECK(differing_pixels(none, render(0.0f, 0.0f, 3.0f)) == 0);

    // Put mist sites within the same close view as the chimney smoke.
    constexpr int subpixel = pat::mapdata::kRiverSubpixel;
    const int river_x = std::clamp(static_cast<int>(sites.front().x), 8, static_cast<int>(fx.map.width) - 9);
    const int river_y = std::min(static_cast<int>(sites.front().y) + 4, static_cast<int>(fx.map.height) - 1);
    const std::array rivers = {pat::mapdata::River{1,
                                                   8,
                                                   "mist",
                                                   {{(river_x - 8) * subpixel, river_y * subpixel, 8},
                                                    {(river_x + 8) * subpixel, river_y * subpixel, 8}}}};
    towns = make_towns(rivers);
    const auto captured_clear = render(0.0f, 0.0f, 3.0f, true);
    const auto captured_smoke = render(1.0f, 0.0f, 3.0f, true);
    CHECK(differing_pixels(captured_clear, captured_smoke) > 20);
    CHECK(differing_pixels(captured_smoke, render(1.0f, 0.0f, 4.7f, true)) > 0);
    const auto captured_puffs = render(1.0f, 1.0f, 3.0f, true);
    CHECK(differing_pixels(captured_smoke, captured_puffs) > 20);
    CHECK(differing_pixels(captured_puffs, render(1.0f, 1.0f, 4.7f, true)) > 0);
    CHECK(captured_smoke == render(1.0f, 0.0f, 3.0f, true));
    CHECK(captured_clear == render(0.0f, 0.0f, 3.0f, true));
    CHECK(captured_puffs == render(1.0f, 1.0f, 3.0f, true));
}

TEST_CASE("Map view: bird flocks draw and repeat at the same frame time") {
    MapFixture fx;
    pat::content::SettlementInputs inputs;
    inputs.capital = "p0001";
    const auto sites = pat::content::build_settlement_sites(fx.map, inputs);
    const auto capital = std::find_if(sites.begin(), sites.end(), [](const auto& site) {
        return site.rank == pat::mapdata::SettlementRank::Capital;
    });
    REQUIRE(capital != sites.end());
    pat::engine::MapViewDesc desc;
    desc.settlements = std::span(&*capital, 1);
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.camera.set_focus(capital->x, capital->y);
    fx.camera.set_distance(32.0f);

    pat::engine::MapFrame frame = fx.frame();
    frame.style.winter = 1.0f;
    frame.time_s = 2.0f;
    const auto off = fx.render(frame);
    frame.style.birds = 1.0f;
    const auto at_two = fx.render(frame);
    CHECK(differing_pixels(off, at_two) > 10);
    frame.time_s = 3.0f;
    CHECK(differing_pixels(at_two, fx.render(frame)) > 10);
    frame.time_s = 2.0f;
    CHECK(differing_pixels(at_two, fx.render(frame)) == 0);

    frame.style.winter = 0.0f;
    const auto summer = fx.render(frame);
    frame.style.birds = 0.0f;
    CHECK(differing_pixels(summer, fx.render(frame)) == 0);  // no river or lake
}

TEST_CASE("Map view: settlements - buildings near the camera, markers far away, nothing when off") {
    MapFixture fx;
    pat::content::SettlementInputs inputs;
    inputs.capital = "p0001";
    const std::vector<pat::mapdata::SettlementSite> sites =
        pat::content::build_settlement_sites(fx.map, inputs);
    REQUIRE_FALSE(sites.empty());
    pat::engine::MapViewDesc desc;
    desc.settlements = sites;
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    std::unique_ptr<pat::engine::IMapView> towns = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    towns->set_mode(pat::engine::MapMode::Terrain);
    CHECK(towns->settlement_site_count() > sites.size());
    CHECK(fx.view->settlement_site_count() == 0);
    CHECK(pat::engine::winter_style_1703().settlements > 0.0f);
    CHECK(pat::engine::MapStyle{}.settlements == 0.0f);

    const auto render = [&fx](pat::engine::IMapView& view, float strength) {
        pat::engine::MapFrame f = fx.frame();
        f.style = pat::engine::seasonal_style(0.0f, 0.0f);
        f.style.forest = 0.0f;
        f.style.farmland = 0.0f;
        f.style.settlements = strength;
        f.style.smoke = 0.0f;  // the puffs of A12 have a test of their own
        f.style.mist = 0.0f;
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view.draw(f);
        auto px = fx.renderer->capture();
        fx.renderer->end_frame();
        return px;
    };
    // Close to the capital.
    fx.camera.set_focus(sites[0].x, sites[0].y);
    fx.camera.set_distance(25.0f);
    const auto plain = render(*fx.view, 1.0f);
    CHECK(differing_pixels(plain, render(*towns, 0.0f)) == 0);  // off: the frame is untouched
    const auto near = render(*towns, 1.0f);
    CHECK(differing_pixels(plain, near) > 500);
    CHECK(differing_pixels(near, render(*towns, 1.0f)) == 0);  // the same town in every frame
    for (int i = 0; i < 4; ++i) {
        (void)render(*towns, 1.0f);  // the count is read back a few frames late
    }
    const std::size_t near_count = towns->last_building_count();
    CHECK(near_count > 10);

    // At the intermediate distance the smaller silhouettes use their simpler meshes.
    fx.camera.set_distance(65.0f);
    CHECK(differing_pixels(render(*fx.view, 1.0f), render(*towns, 1.0f)) > 100);

    // Far away: one marker per main settlement.
    fx.camera.set_focus(128.0f, 64.0f);
    fx.camera.set_distance(480.0f);
    const auto far_plain = render(*fx.view, 1.0f);
    const auto far_towns = render(*towns, 1.0f);
    for (int i = 0; i < 4; ++i) {
        (void)render(*towns, 1.0f);
    }
    CHECK(towns->last_building_count() < near_count);
    CHECK(towns->last_building_count() <= towns->settlement_site_count());
    CHECK(differing_pixels(far_plain, far_towns) > 0);
}

TEST_CASE(
    "Map view: six procedural city silhouettes use the production atlas and preserve frame determinism") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto largest = std::max_element(fx.map.province_list.begin(),
                                          fx.map.province_list.end(),
                                          [](const auto& a, const auto& b) { return a.area_px < b.area_px; });
    const auto anchor = pat::mapdata::province_anchor(fx.map, *largest);
    pat::mapdata::SettlementSite site;
    site.x = static_cast<float>(anchor.x) + 0.5f;
    site.y = static_cast<float>(anchor.y) + 0.5f;
    site.province = largest->id;
    site.seed = 1703;
    fx.camera.set_focus(site.x, site.y);
    fx.camera.set_distance(20.0f);
    auto frame = fx.frame();
    frame.style = pat::engine::seasonal_style(0.0f, 0.0f);
    frame.style.forest = 0.0f;
    frame.style.farmland = 0.0f;
    frame.style.smoke = 0.0f;
    frame.style.mist = 0.0f;
    const auto render = [&](pat::engine::IMapView& view) {
        REQUIRE(fx.renderer->begin_frame({0.02f, 0.02f, 0.02f, 1.0f}));
        view.draw(frame);
        auto pixels = fx.renderer->capture();
        fx.renderer->end_frame();
        return pixels;
    };
    const auto plain = render(*fx.view);
    std::vector<std::vector<std::uint8_t>> variants;
    for (const auto rank : {pat::mapdata::SettlementRank::Capital, pat::mapdata::SettlementRank::Town}) {
        for (const auto style : {pat::engine::CitySilhouetteStyle::Masonry,
                                 pat::engine::CitySilhouetteStyle::TentRoof,
                                 pat::engine::CitySilhouetteStyle::Timber}) {
            site.rank = rank;
            pat::engine::MapViewDesc desc;
            desc.settlements = std::span(&site, 1);
            pat::engine::CitySilhouetteDesc shape;
            shape.rank = rank;
            shape.style = style;
            shape.seed = site.seed;
            desc.city_silhouette = shape;
            auto created = fx.renderer->create_map_view(fx.map, desc);
            REQUIRE(created.has_value());
            auto view = std::move(created).value();
            view->set_mode(pat::engine::MapMode::Terrain);
            auto pixels = render(*view);
            CHECK(differing_pixels(plain, pixels) > 100);
            CHECK(differing_pixels(pixels, render(*view)) == 0);
            for (const auto& previous : variants) {
                CHECK(differing_pixels(previous, pixels) > 0);
            }
            variants.push_back(std::move(pixels));
        }
    }
}

TEST_CASE("Map view: a dated city landmark appears without recreating the view") {
    MapFixture fx;
    // Confine the test grove to the future clearing so the whole frame can be compared
    // against bare ground without unrelated crowns and overlapping contact shadows.
    std::fill(fx.map.heights.begin(), fx.map.heights.end(), std::uint16_t{20000});
    fx.map.sea_level = 10000;
    std::fill(fx.map.materials.begin(),
              fx.map.materials.end(),
              static_cast<std::uint8_t>(pat::mapdata::Material::Plains));
    fx.map.vegetation.shift = 0;
    for (auto& plane : fx.map.vegetation.density) {
        plane.assign(fx.map.pixel_count(), 0);
    }
    const auto x = fx.map.width / 2U;
    const auto y = fx.map.height / 2U;
    auto& trees = fx.map.vegetation.density[static_cast<std::size_t>(pat::mapdata::Vegetation::Conifer)];
    for (auto py = y - 1; py <= y + 1; ++py) {
        for (auto px = x - 1; px <= x + 1; ++px) {
            trees[fx.map.index(px, py)] = 255;
        }
    }
    pat::mapdata::CityLandmark landmark;
    landmark.site.x = static_cast<float>(x) + 0.5f;
    landmark.site.y = static_cast<float>(y) + 0.5f;
    landmark.site.rank = pat::mapdata::SettlementRank::Ostrog;
    landmark.standalone = true;
    landmark.visible_from = pat::sim::Date::from_ymd(1703, 5, 16).days();
    landmark.plan.limewashed = true;
    landmark.plan.parts.push_back({pat::mapdata::LandmarkKind::StoneTower, {}, 0.0f, 1.0f, 1.0f});
    pat::engine::MapViewDesc desc;
    desc.landmarks = std::span(&landmark, 1);
    auto created = fx.renderer->create_map_view(fx.map, desc);
    REQUIRE(created.has_value());
    fx.view = std::move(created).value();
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    fx.camera.set_focus(landmark.site.x, landmark.site.y);
    fx.camera.set_distance(20.0f);

    auto frame = fx.frame();
    frame.light.shadow_steps = 0;
    frame.style.settlements = 1.0f;
    frame.weather_day = landmark.visible_from - 1;
    const auto before = fx.render(frame);
    ++frame.weather_day;
    const auto after = fx.render(frame);
    CHECK(differing_pixels(before, after) > 10);
    --frame.weather_day;
    CHECK(differing_pixels(before, fx.render(frame)) == 0);

    // Check the vegetation separately: no early clearing, no trees inside the fort,
    // and no permanent scar after rewinding a capture across the founding date.
    frame.style.settlements = 0.0f;
    frame.style.forest = 1.0f;
    const auto wooded = fx.render(frame);
    ++frame.weather_day;
    const auto cleared = fx.render(frame);
    CHECK(differing_pixels(wooded, cleared) > 10);
    CHECK(cleared == before);
    --frame.weather_day;
    CHECK(differing_pixels(wooded, fx.render(frame)) == 0);
}

TEST_CASE("Map view: painted borders - thin ink lines, soft gold contour and fill of the selected province") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    pat::engine::MapFrame legacy = fx.frame();
    legacy.style = pat::engine::winter_style_1703();
    legacy.style.borders = false;
    pat::engine::MapFrame painted = legacy;
    painted.style.borders = true;
    CHECK(pat::engine::winter_style_1703().borders);  // the reference look paints the borders

    const auto old_px = fx.render(legacy);
    const auto base = fx.render(painted);
    CHECK(differing_pixels(base, fx.render(painted)) == 0);  // stable
    // The thin lines change a modest part of the picture.
    CHECK(differing_pixels(old_px, base) > 300);
    CHECK(differing_pixels(old_px, base) < 640U * 360U / 3U);

    // Gold contour #d2b77d: counted as "close to gold" so the sky/snow cannot fake it.
    const auto gold_pixels = [](const std::vector<std::uint8_t>& px) {
        std::size_t n = 0;
        for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
            n += (std::abs(px[i] - 210) <= 22 && std::abs(px[i + 1] - 183) <= 22 &&
                  std::abs(px[i + 2] - 125) <= 26)
                     ? 1U
                     : 0U;
        }
        return n;
    };

    // A province near the middle of the view.
    std::uint16_t middle = 0;
    float best = 1.0e9f;
    for (const pat::mapdata::Province& p : fx.map.province_list) {
        const float dx = static_cast<float>(p.centroid_x) - 128.0f;
        const float dy = static_cast<float>(p.centroid_y) - 64.0f;
        if (dx * dx + dy * dy < best) {
            best = dx * dx + dy * dy;
            middle = p.id;
        }
    }
    REQUIRE(middle != 0);
    const auto selected = fx.render([&] {
        auto f = painted;
        f.selected = middle;
        return f;
    }());
    CHECK(gold_pixels(selected) > gold_pixels(base) + 60);

    // The contour has a soft edge: the pixels it changes take many different values (a hard line would take
    // few).
    std::set<std::uint32_t> levels;
    std::size_t changed = 0;
    for (std::size_t i = 0; i + 3 < base.size(); i += 4) {
        if (base[i] != selected[i] || base[i + 1] != selected[i + 1] || base[i + 2] != selected[i + 2]) {
            ++changed;
            levels.insert(static_cast<std::uint32_t>(selected[i]) << 16 |
                          static_cast<std::uint32_t>(selected[i + 1]) << 8 | selected[i + 2]);
        }
    }
    CHECK(changed > 200);
    CHECK(levels.size() > 40);

    // Hover is only a highlight: it never draws a gold contour.
    auto hover_frame = painted;
    hover_frame.hovered = middle;
    const auto hovered = fx.render(hover_frame);
    CHECK(differing_pixels(base, hovered) > 100);
    CHECK(gold_pixels(hovered) <= gold_pixels(base) + 5);

    // Without painted borders the old look is untouched: the selection is the old yellow tint, no gold line.
    auto old_selected = legacy;
    old_selected.selected = middle;
    CHECK(differing_pixels(old_px, fx.render(old_selected)) > 100);
}

TEST_CASE("Map view: the sea is animated and only the water changes with time") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    pat::engine::MapFrame a = fx.frame();
    a.time_s = 0.0f;
    pat::engine::MapFrame b = a;
    b.time_s = 7.0f;
    const auto at_0 = fx.render(a);
    const auto at_7 = fx.render(b);
    const std::size_t differing = differing_pixels(at_0, at_7);
    CHECK(differing > 500);  // waves moved

    // Land is not animated: pixels that differ are bluish (water), and the same frame twice is identical.
    std::size_t land_changes = 0;
    for (std::size_t i = 0; i + 3 < at_0.size(); i += 4) {
        const bool changed = at_0[i] != at_7[i] || at_0[i + 1] != at_7[i + 1] || at_0[i + 2] != at_7[i + 2];
        const bool water_like = at_0[i + 2] > at_0[i] && at_0[i + 2] > at_0[i + 1];
        land_changes += changed && !water_like ? 1U : 0U;
    }
    CHECK(land_changes < differing / 20 + 5);
    CHECK(differing_pixels(fx.render(a), at_0) == 0);
}

TEST_CASE("Map view: night is darker than noon and dusk is warmer than noon") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    const auto mean_rgb = [&](float elevation_deg) {
        pat::engine::MapFrame f = fx.frame();
        f.light.sun_elevation_deg = elevation_deg;
        const auto px = fx.render(f);
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        std::size_t n = 0;
        for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
            r += px[i];
            g += px[i + 1];
            b += px[i + 2];
            ++n;
        }
        return std::array<double, 3>{
            r / static_cast<double>(n), g / static_cast<double>(n), b / static_cast<double>(n)};
    };
    const auto noon = mean_rgb(55.0f);
    const auto dusk = mean_rgb(4.0f);
    const auto night = mean_rgb(-25.0f);
    const auto luma = [](const std::array<double, 3>& c) { return c[0] * 0.3 + c[1] * 0.6 + c[2] * 0.1; };
    CHECK(luma(night) < luma(noon) * 0.6);
    CHECK(luma(night) < luma(dusk));
    CHECK(dusk[0] / dusk[2] > noon[0] / noon[2]);    // warmer at dusk
    CHECK(night[2] / night[0] > noon[2] / noon[0]);  // bluer at night
}

TEST_CASE("Map view: selection highlight lands on the province the CPU says is under the pixel") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Owners);
    const auto plain = fx.render(fx.frame());

    const pat::engine::TerrainGeometry geometry = fx.view->geometry();
    const pat::engine::HeightfieldPicker picker(fx.map, geometry);
    const pat::engine::Mat4 view_proj = fx.camera.view_projection(640.0f / 360.0f);
    int verified = 0;
    for (const pat::mapdata::Province& p : fx.map.province_list) {
        // Screen pixel of this province's centroid.
        const float wx = static_cast<float>(p.centroid_x) + 0.5f;
        const float wy = static_cast<float>(p.centroid_y) + 0.5f;
        const pat::engine::Vec3 world{wx, wy, picker.height_at(wx, wy)};
        const auto clip = pat::engine::transform_point(view_proj, world);
        if (clip.x < -0.9f || clip.x > 0.9f || clip.y < -0.9f || clip.y > 0.9f || clip.z < 0.0f ||
            clip.z > 1.0f) {
            continue;  // off screen from this camera
        }
        const int sx = static_cast<int>((clip.x * 0.5f + 0.5f) * 640.0f);
        const int sy = static_cast<int>((0.5f - clip.y * 0.5f) * 360.0f);

        // The CPU picker must agree about what is under that pixel...
        pat::engine::Vec3 origin;
        pat::engine::Vec3 dir;
        REQUIRE(pat::engine::make_pick_ray(view_proj,
                                           static_cast<float>(sx) + 0.5f,
                                           static_cast<float>(sy) + 0.5f,
                                           640.0f,
                                           360.0f,
                                           origin,
                                           dir));
        const auto hit = picker.raycast(origin, dir, 5000.0f);
        if (!hit.hit || picker.province_at(hit.point.x, hit.point.y) != p.id) {
            continue;  // a neighbouring province or an occluding ridge: only check unambiguous provinces
        }
        // ...and the GPU highlights exactly that province there.
        const auto selected = fx.render(fx.frame(0, p.id));
        const std::size_t i = (static_cast<std::size_t>(sy) * 640 + static_cast<std::size_t>(sx)) * 4;
        const int dr = selected[i] - plain[i];
        const int db = selected[i + 2] - plain[i + 2];
        CHECK(dr > 0);   // warm highlight tint
        CHECK(dr > db);  // yellowish: red rises more than blue
        // Selecting a different province leaves this pixel untouched.
        const std::uint16_t other = p.id == 1 ? 2 : 1;
        const auto elsewhere = fx.render(fx.frame(0, other));
        CHECK(elsewhere[i] == plain[i]);
        CHECK(elsewhere[i + 1] == plain[i + 1]);
        CHECK(elsewhere[i + 2] == plain[i + 2]);
        if (++verified >= 4) {
            break;
        }
    }
    CHECK(verified >= 3);
}

TEST_CASE("Map view: background polities - one muted area per polity, a state border, no inner borders") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Owners);
    pat::engine::MapFrame painted = fx.frame();
    painted.style = pat::engine::winter_style_1703();
    pat::engine::MapFrame legacy = painted;  // the same look without the border layer
    legacy.style.borders = false;
    const std::size_t n = fx.map.province_list.size();
    // RGBA8 with red in the lowest byte; alpha = number of the background polity.
    const auto polity = [](std::uint32_t r, std::uint32_t g, std::uint32_t b, std::uint32_t k) {
        return r | (g << 8U) | (b << 16U) | (k << 24U);
    };

    const auto base = fx.render(painted);
    CHECK(differing_pixels(fx.render(legacy), base) > 300);  // the province borders

    // The whole map one background polity: no borders between its provinces are left.
    fx.view->set_backdrop(std::vector<std::uint32_t>(n + 1, polity(40, 70, 190, 1)));
    const auto all_background = fx.render(painted);
    CHECK(differing_pixels(all_background, fx.render(painted)) == 0);  // deterministic
    CHECK(differing_pixels(all_background, base) >
          640U * 360U / 20U);  // the land: muted, the polity's colour
    CHECK(differing_pixels(fx.render(legacy), all_background) < 40);

    // The eastern provinces are a background polity, the rest is the game: a state border appears between
    // them, and the game's provinces keep their borders.
    std::vector<std::uint32_t> half(n + 1, 0U);
    for (const pat::mapdata::Province& p : fx.map.province_list) {
        if (p.centroid_x > fx.map.width / 2) {
            half[p.id] = polity(40, 70, 190, 1);
        }
    }
    fx.view->set_backdrop(half);
    const auto split = fx.render(painted);
    const std::size_t split_lines = differing_pixels(fx.render(legacy), split);
    CHECK(split_lines > 150);
    CHECK(split_lines < differing_pixels(fx.render(legacy), base) + 400);

    // All zero: the backdrop is gone and the picture is the original one.
    fx.view->set_backdrop(std::vector<std::uint32_t>(n + 1, 0U));
    CHECK(differing_pixels(fx.render(painted), base) == 0);
}

TEST_CASE("Map view: palettes can be replaced from simulation values") {
    MapFixture fx;
    const std::size_t n = fx.map.province_list.size();
    const auto solid = [&](std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        std::vector<std::uint32_t> colors(n + 1,
                                          0xFF000000U | (static_cast<std::uint32_t>(b) << 16U) |
                                              (static_cast<std::uint32_t>(g) << 8U) | r);
        return colors;
    };
    // Mean (red - blue) over the frame: land takes on the palette colour, the sea is unaffected.
    const auto red_minus_blue = [](const std::vector<std::uint8_t>& px) {
        double sum = 0.0;
        for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
            sum += static_cast<double>(px[i]) - static_cast<double>(px[i + 2]);
        }
        return sum / static_cast<double>(px.size() / 4);
    };

    fx.view->set_mode(pat::engine::MapMode::Owners);
    fx.view->set_palette(pat::engine::MapMode::Owners, solid(255, 0, 0));
    const double red = red_minus_blue(fx.render(fx.frame()));
    fx.view->set_palette(pat::engine::MapMode::Owners, solid(0, 0, 255));
    const double blue = red_minus_blue(fx.render(fx.frame()));
    CHECK(red - blue > 20.0);  // the current mode's palette updates immediately

    // Updating another mode changes nothing on screen until that mode is selected.
    fx.view->set_palette(pat::engine::MapMode::Mood, solid(255, 0, 0));
    const double still_blue = red_minus_blue(fx.render(fx.frame()));
    CHECK(still_blue == doctest::Approx(blue));
    fx.view->set_mode(pat::engine::MapMode::Mood);
    CHECK(red_minus_blue(fx.render(fx.frame())) - blue > 20.0);

    // Short spans update only the leading entries; extra entries are ignored.
    fx.view->set_palette(pat::engine::MapMode::Mood, solid(0, 0, 255));
    const double all_blue = red_minus_blue(fx.render(fx.frame()));
    std::vector<std::uint32_t> one_red(2, 0xFF0000FFU);  // province 1 red, index 0 irrelevant
    fx.view->set_palette(pat::engine::MapMode::Mood, one_red);
    const double with_one_red = red_minus_blue(fx.render(fx.frame()));
    CHECK(with_one_red >= all_blue);
    std::vector<std::uint32_t> huge(100000, 0xFF0000FFU);
    fx.view->set_palette(pat::engine::MapMode::Mood, huge);  // must not overflow
    CHECK(red_minus_blue(fx.render(fx.frame())) > all_blue);
}

TEST_CASE("Map view: rendering coexists with quads in one frame") {
    MapFixture fx;
    REQUIRE(fx.renderer->begin_frame({0, 0, 0, 1}));
    fx.view->draw(fx.frame());
    const Quad q{10, 10, 50, 50, {1.0f, 0.0f, 1.0f, 1.0f}};
    fx.renderer->draw_quads(std::array{q});  // drawn after the map: pipeline state must have been restored
    const auto px = fx.renderer->capture();
    fx.renderer->end_frame();
    const Rgba p = pixel(px, 640, 30, 30);
    CHECK(p.r == 255);
    CHECK(p.g == 0);
    CHECK(p.b == 255);
}

TEST_CASE("Map lighting: the golden hour preset - low warm sun behind the map, sky on, defaults untouched") {
    const pat::engine::MapLighting golden = pat::engine::golden_hour_lighting();
    CHECK(golden.sun_elevation_deg >= 12.0f);
    CHECK(golden.sun_elevation_deg <= 15.0f);
    CHECK(golden.sun_azimuth_deg > 0.0f);  // north-east: behind the map (north up) and to the right
    CHECK(golden.sun_azimuth_deg < 90.0f);
    CHECK(golden.shadow_steps > 0);
    CHECK(golden.shadow_strength > 0.2f);  // soft shadows: present, but far from fully dark
    CHECK(golden.shadow_strength < 0.7f);
    CHECK(golden.sky);
    CHECK(golden.custom_haze);
    CHECK(golden.haze_rgb[0] ==
          pat::engine::kGoldenHourSky.horizon[0]);  // the haze is the colour of the horizon

    // The light is warm (red > green > blue) at this elevation.
    const pat::engine::SkyColors colors = pat::engine::sky_colors(golden.sun_elevation_deg);
    CHECK(colors.sun[0] > colors.sun[1]);
    CHECK(colors.sun[1] > colors.sun[2]);
    CHECK(pat::engine::kGoldenHourSky.gold[0] > pat::engine::kGoldenHourSky.gold[2]);

    // A default MapLighting has none of it: the pictures made before the sky existed stay as they were.
    const pat::engine::MapLighting plain;
    CHECK_FALSE(plain.sky);
    CHECK_FALSE(plain.custom_haze);
    CHECK(plain.sun_intensity == 1.0f);
    CHECK(plain.sun_elevation_deg == 38.0f);
}

TEST_CASE(
    "Map view: sky - only the empty pixels change, the horizon is the shared haze colour, stable frames") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    pat::engine::MapFrame styled = fx.frame();
    styled.style = pat::engine::winter_style_1703();
    styled.style.vignette = 0.0f;
    styled.light = pat::engine::golden_hour_lighting();
    pat::engine::MapFrame no_sky = styled;
    no_sky.light.sky = false;
    const auto empty = fx.render(no_sky);  // the clear colour shows beyond the map
    pat::engine::MapFrame flat = styled;
    flat.light.sky_gold = 0.0f;
    const auto with_sky = fx.render(styled);
    const auto no_clouds = fx.render(flat);

    // The sky replaces the clear colour and nothing else: the terrain pixels are identical (except near the
    // map edge, which dissolves into the haze so that it runs into the sky without a seam).
    const auto frame_hash = [](const std::vector<std::uint8_t>& px) { return pat::core::hash_bytes(px); };
    CHECK(frame_hash(with_sky) == frame_hash(fx.render(styled)));  // deterministic
    CHECK(frame_hash(with_sky) != frame_hash(empty));
    std::size_t sky_pixels = 0;
    std::size_t terrain_pixels = 0;
    std::size_t terrain_changed = 0;
    std::size_t terrain_changed_central = 0;
    std::array<double, 3> mean{};
    for (std::size_t i = 0; i + 3 < empty.size(); i += 4) {
        const bool clear = empty[i] == 5 && empty[i + 1] == 5 && empty[i + 2] == 5;  // 0.02 * 255
        const bool changed =
            empty[i] != with_sky[i] || empty[i + 1] != with_sky[i + 1] || empty[i + 2] != with_sky[i + 2];
        const std::size_t px_x = (i / 4) % 640;
        const std::size_t px_y = (i / 4) / 640;
        const bool central = px_x > 200 && px_x < 440 && px_y > 110 && px_y < 250;
        if (!clear) {
            ++terrain_pixels;
            terrain_changed += changed ? 1U : 0U;
            terrain_changed_central += (changed && central) ? 1U : 0U;
        } else if (changed) {
            ++sky_pixels;
            for (std::size_t c = 0; c < 3; ++c) {
                mean[c] += static_cast<double>(no_clouds[i + c]);
            }
        }
    }
    CHECK(terrain_changed * 5 < terrain_pixels);  // only a ring along the map edge
    CHECK(terrain_changed_central * 20 < terrain_pixels);
    CHECK(sky_pixels > 5000);  // a good part of the small test map's frame is background

    // Without the gold clouds the ground beyond the map is the horizon colour #80827e (graded like the
    // terrain).
    for (std::size_t c = 0; c < 3; ++c) {
        mean[c] /= static_cast<double>(sky_pixels);
    }
    CHECK(mean[0] == doctest::Approx(128.0).epsilon(0.04));
    CHECK(mean[1] == doctest::Approx(130.0).epsilon(0.04));
    CHECK(mean[2] == doctest::Approx(126.0).epsilon(0.04));

    // Looking at the horizon (a low camera), the sky above it has the gold cloud band on the sunset side.
    fx.camera.rotate(0.0f, -1.2f);
    pat::engine::MapFrame low = styled;
    low.view_proj = fx.camera.view_projection(640.0f / 360.0f);
    low.eye = fx.camera.eye();
    low.zoom_fraction = fx.camera.zoom_fraction();
    pat::engine::MapFrame low_flat = low;
    low_flat.light.sky_gold = 0.0f;
    CHECK(differing_pixels(fx.render(low), fx.render(low_flat)) > 300);

    // The default lighting draws no sky: identical to the frame before the feature (clear colour behind the
    // map).
    pat::engine::MapFrame plain = fx.frame();
    const auto before = fx.render(plain);
    plain.light = pat::engine::MapLighting{};
    CHECK(differing_pixels(before, fx.render(plain)) == 0);
}

TEST_CASE("Map view: seasonal precipitation is visible, sparse in summer and reproducible") {
    using pat::engine::PrecipitationKind;
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    pat::engine::MapFrame frame = fx.frame();
    frame.weather_day = pat::sim::Date::from_ymd(1703, 1, 15).days();
    const auto clear = fx.render(frame);

    frame.style.precipitation = 1.0f;
    const auto snow = fx.render(frame);
    CHECK(differing_pixels(clear, snow) > 40);
    frame.precipitation_kind = PrecipitationKind::Rain;
    const auto rain = fx.render(frame);
    CHECK(differing_pixels(clear, rain) > 40);
    CHECK(differing_pixels(snow, rain) > 80);
    frame.precipitation_kind = PrecipitationKind::Drizzle;
    const auto drizzle = fx.render(frame);
    CHECK(differing_pixels(clear, drizzle) > 10);
    CHECK(total_difference(clear, drizzle) < total_difference(clear, rain));

    frame.precipitation_kind = PrecipitationKind::Snow;
    ++frame.weather_day;
    CHECK(differing_pixels(snow, fx.render(frame)) > 40);
    --frame.weather_day;
    frame.style.half_precipitation_density = true;
    const auto low = fx.render(frame);
    CHECK(differing_pixels(clear, low) > 20);
    CHECK(differing_pixels(clear, low) < differing_pixels(clear, snow));
    frame.style.half_precipitation_density = false;
    CHECK(differing_pixels(snow, fx.render(frame)) == 0);
    frame.style.precipitation = 0.0f;
    CHECK(differing_pixels(clear, fx.render(frame)) == 0);
}

// ---- capture mode (E5-A14): the same pose and time give the same frame, down to the bytes of the PNG

namespace {

using pat::content::CapturePose;

// A frame of the capture mode: camera at `pose`, the winter look in the golden hour, the clock of the frame.
std::vector<std::uint8_t> capture_frame(MapFixture& fx, const CapturePose& pose, float time_s) {
    pat::game::apply_pose(fx.camera, pose, fx.view->geometry());
    pat::engine::MapFrame f = fx.frame();
    f.style = pat::engine::winter_style_1703();
    f.style.capture_dof = f.style.painterly;
    f.light = pat::engine::golden_hour_lighting();
    f.time_s = time_s;
    return fx.render(f);
}

// The bytes of the PNG file the capture mode writes for these pixels, as a hash.
std::uint64_t png_hash(const std::vector<std::uint8_t>& rgba, const char* tag) {
    const std::filesystem::path path = pat::test::temp_path(tag);
    REQUIRE(pat::engine::write_png_file(path, 640, 360, rgba));
    const std::string bytes = pat::test::read_text(path);
    std::filesystem::remove(path);
    REQUIRE(bytes.size() > 100);
    CHECK(bytes.compare(1, 3, "PNG") == 0);
    return pat::core::hash_bytes(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
}

}  // namespace

TEST_CASE(
    "Capture: the same preset gives the same frame and the same PNG, another pose or time another one") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    CapturePose pose;
    pose.focus_x = 0.5f;
    pose.focus_y = 0.55f;
    pose.distance = 0.9f;
    pose.yaw_deg = 20.0f;
    pose.tilt_deg = -10.0f;

    const auto first = capture_frame(fx, pose, 0.0f);
    const auto again = capture_frame(fx, pose, 0.0f);
    CHECK(differing_pixels(first, again) == 0);
    CHECK(png_hash(first, "patriarch_capture_a.png") == png_hash(again, "patriarch_capture_b.png"));

    // Another camera between the two shots leaves no trace: the pose is all a frame depends on.
    CapturePose elsewhere = pose;
    elsewhere.focus_x = 0.2f;
    elsewhere.yaw_deg = -60.0f;
    const auto moved = capture_frame(fx, elsewhere, 0.0f);
    CHECK(differing_pixels(first, moved) > 2000);
    CHECK(differing_pixels(first, capture_frame(fx, pose, 0.0f)) == 0);

    // The clock moves the sea, snow and cloud shadows. It comes from the capture schedule.
    const pat::game::FrameSchedule schedule = pat::game::FrameSchedule::make(60, 2.0f);
    const auto at_0 = capture_frame(fx, pose, schedule.time_s(0));
    const auto at_90 = capture_frame(fx, pose, schedule.time_s(90));
    CHECK(differing_pixels(at_0, at_90) > 200);
    CHECK(differing_pixels(at_90, capture_frame(fx, pose, schedule.time_s(90))) == 0);
}

TEST_CASE("Capture: a flight renders frame for frame the same however often it is played") {
    MapFixture fx;
    fx.view->set_mode(pat::engine::MapMode::Terrain);
    CapturePose a;
    a.focus_x = 0.3f;
    a.focus_y = 0.5f;
    a.distance = 1.2f;
    CapturePose b;
    b.focus_x = 0.7f;
    b.focus_y = 0.45f;
    b.distance = 0.6f;
    b.yaw_deg = 40.0f;
    b.tilt_deg = -15.0f;
    const pat::game::CameraFlight flight({a, b}, false);
    const pat::game::FrameSchedule schedule = pat::game::FrameSchedule::make(10, 1.0f);
    REQUIRE(schedule.frames == 10);

    const auto play = [&](std::int32_t frame) {
        return capture_frame(fx, flight.sample(schedule.path_u(frame)), schedule.time_s(frame));
    };
    // Play it forward, then backwards and out of order: every frame is a function of its number only.
    std::vector<std::vector<std::uint8_t>> forward;
    for (std::int32_t i = 0; i < schedule.frames; ++i) {
        forward.push_back(play(i));
    }
    for (std::int32_t i = schedule.frames - 1; i >= 0; i -= 3) {
        CHECK(differing_pixels(forward[static_cast<std::size_t>(i)], play(i)) == 0);
    }
    // The camera really flies: the first and the last frames, and neighbours near the middle, differ.
    CHECK(differing_pixels(forward.front(), forward.back()) > 3000);
    CHECK(differing_pixels(forward[4], forward[5]) > 100);
}

#endif  // _WIN32
