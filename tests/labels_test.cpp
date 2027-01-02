// Map labels (E3-T05): SDF font atlas and text layout, label placement (zoom LOD, overlap culling),
// label generation for a map, and the SDF text renderer. Font-dependent tests skip without the PT Serif file.

#include "pat/engine/camera.hpp"
#include "pat/engine/label_layout.hpp"
#include "pat/engine/map_labels.hpp"
#include "pat/engine/renderer.hpp"
#include "pat/engine/sdf_font.hpp"
#include "pat/mapdata/map_gen.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <span>
#include <utility>

#include "test_fonts.hpp"

using namespace pat::engine;
namespace mapdata = pat::mapdata;

namespace {

bool have_times() {
    return std::filesystem::exists(pat::test::game_label_font());
}

/// An atlas without a font file: every glyph is a 24-pixel square tile of a synthetic distance field.
SdfAtlas make_block_atlas() {
    SdfAtlas atlas;
    atlas.width = 64;
    atlas.height = 64;
    atlas.font_px = 40.0f;
    atlas.spread = 8.0f;
    atlas.ascent = 30.0f;
    atlas.descent = 8.0f;
    atlas.line_height = 40.0f;
    atlas.pixels.assign(64 * 64, 0);
    // A 32x32 tile at (0,0): a square of half-size 12 centred in it; distance mapped like FreeType's SDF.
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            const float dx = std::fabs(static_cast<float>(x) + 0.5f - 16.0f) - 12.0f;
            const float dy = std::fabs(static_cast<float>(y) + 0.5f - 16.0f) - 12.0f;
            const float outside =
                std::sqrt(std::max(dx, 0.0f) * std::max(dx, 0.0f) + std::max(dy, 0.0f) * std::max(dy, 0.0f));
            const float inside = std::min(std::max(dx, dy), 0.0f);
            const float signed_distance = outside + inside;  // negative inside
            const float v = 0.5f - signed_distance / (2.0f * atlas.spread);
            atlas.pixels[static_cast<std::size_t>(y) * 64 + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f);
        }
    }
    const auto add_range = [&](char32_t first, char32_t last) {
        for (char32_t cp = first; cp <= last; ++cp) {
            SdfGlyph g;
            g.codepoint = cp;
            g.u0 = 0.0f;
            g.v0 = 0.0f;
            g.u1 = 32.0f / 64.0f;
            g.v1 = 32.0f / 64.0f;
            g.width = 32.0f;
            g.height = 32.0f;
            g.bearing_x = 0.0f;
            g.bearing_y = 28.0f;
            g.advance = cp == U' ' ? 12.0f : 26.0f;
            if (cp == U' ') {
                g.width = 0.0f;  // like real fonts: a space only advances
                g.height = 0.0f;
            }
            atlas.glyphs.push_back(g);
        }
    };
    add_range(0x20, 0x7E);
    add_range(0x0401, 0x0401);
    add_range(0x0410, 0x044F);
    add_range(0x0451, 0x0451);
    {
        // The city marker: a centred tile that does not advance the pen, like the real synthetic glyph.
        SdfGlyph g;
        g.codepoint = kMarkerGlyph;
        g.u1 = 32.0f / 64.0f;
        g.v1 = 32.0f / 64.0f;
        g.width = 32.0f;
        g.height = 32.0f;
        g.bearing_x = -16.0f;
        g.bearing_y = 16.0f;
        g.advance = 0.0f;
        atlas.glyphs.push_back(g);
    }
    std::sort(atlas.glyphs.begin(), atlas.glyphs.end(), [](const SdfGlyph& a, const SdfGlyph& b) {
        return a.codepoint < b.codepoint;
    });
    return atlas;
}

std::vector<MapLabel> grid_labels(int cols, int rows, float spacing, float extent, const SdfAtlas& atlas) {
    std::vector<MapLabel> labels;
    std::uint32_t id = 1;
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            MapLabel l;
            l.id = id++;
            l.kind = LabelKind::Province;
            l.text = utf8_to_utf32("Ярославский");
            l.anchor = {static_cast<float>(x) * spacing + spacing * 0.5f,
                        static_cast<float>(y) * spacing + spacing * 0.5f,
                        0.0f};
            l.world_extent = extent;
            l.width_per_px = measure_text(atlas, l.text, 1.0f);
            labels.push_back(std::move(l));
        }
    }
    return labels;
}

LabelLayoutInput camera_input(OrbitCamera& cam, float w, float h) {
    LabelLayoutInput in;
    in.view_proj = cam.view_projection(w / h);
    in.eye = cam.eye();
    in.viewport_w = w;
    in.viewport_h = h;
    in.pixels_per_unit_at_one = h / (2.0f * std::tan(cam.fov_y() * 0.5f));
    return in;
}

Vec3 screen_anchor(float x, float y) {
    return {x / 400.0f - 1.0f, 1.0f - y / 300.0f, 0.5f};
}

void check_country_glyphs(const PlacedLabel& placed, const SdfAtlas& atlas, const LabelLayoutInput& input) {
    CHECK(label_rect_available(placed.bounds, input));
    std::vector<TextQuadGeometry> geometry;
    layout_text(atlas,
                placed.label->text,
                placed.size_px,
                placed.x,
                placed.text_y + placed.size_px * 0.33f,
                geometry,
                placed.spacing_em);
    REQUIRE_FALSE(geometry.empty());
    for (auto glyph : geometry) {
        float ax = 1.0f, ay = 0.0f;
        transform_label_glyph(placed, glyph, ax, ay);
        CHECK(std::hypot(ax, ay) == doctest::Approx(1.0f));
        for (const float sx : {-0.5f, 0.5f}) {
            for (const float sy : {-0.5f, 0.5f}) {
                const float x = glyph.x + glyph.w * 0.5f + ax * sx * glyph.w - ay * sy * glyph.h;
                const float y = glyph.y + glyph.h * 0.5f + ay * sx * glyph.w + ax * sy * glyph.h;
                CHECK(x >= placed.bounds.x0 - 0.001f);
                CHECK(x <= placed.bounds.x1 + 0.001f);
                CHECK(y >= placed.bounds.y0 - 0.001f);
                CHECK(y <= placed.bounds.y1 + 0.001f);
            }
        }
    }
}

}  // namespace

// ---------------------------------------------------------------- text layout

TEST_CASE("utf8_to_utf32: Cyrillic, 4-byte sequences and broken input") {
    CHECK(utf8_to_utf32("abc") == U"abc");
    CHECK(utf8_to_utf32("Ёжик «ё» — №") == U"Ёжик «ё» — №");
    CHECK(utf8_to_utf32("\xF0\x9F\x98\x80") == std::u32string(1, char32_t(0x1F600)));
    CHECK(utf8_to_utf32("\xD0") == std::u32string(1, char32_t(0xFFFD)));  // truncated sequence
    CHECK(utf8_to_utf32("").empty());
}

TEST_CASE("text layout: widths scale with the size and the line is centred") {
    const SdfAtlas atlas = make_block_atlas();
    const std::u32string text = U"Привет";
    CHECK(measure_text(atlas, text, 40.0f) == doctest::Approx(6 * 26.0f));
    CHECK(measure_text(atlas, text, 20.0f) == doctest::Approx(3 * 26.0f));
    CHECK(measure_text(atlas, U"", 20.0f) == 0.0f);

    std::vector<TextQuadGeometry> quads;
    layout_text(atlas, text, 40.0f, 500.0f, 300.0f, quads);
    REQUIRE(quads.size() == 6);
    // Symmetric around the requested centre (all glyphs are the same size here).
    const float left = quads.front().x;
    const float right = quads.back().x + quads.back().w;
    CHECK((left + right) * 0.5f == doctest::Approx(500.0f + (32.0f - 26.0f) * 0.5f).epsilon(0.01));
    // Glyphs advance left to right without overlapping their pen positions.
    for (std::size_t i = 1; i < quads.size(); ++i) {
        CHECK(quads[i].x - quads[i - 1].x == doctest::Approx(26.0f));
    }
    // Vertical position follows the baseline: top = baseline - bearing_y.
    CHECK(quads[0].y == doctest::Approx(300.0f - 28.0f));

    // Half the size: half the geometry.
    std::vector<TextQuadGeometry> small;
    layout_text(atlas, text, 20.0f, 500.0f, 300.0f, small);
    CHECK(small[0].w == doctest::Approx(quads[0].w * 0.5f));

    // Glyphs missing from the atlas are skipped, spaces only advance.
    std::vector<TextQuadGeometry> odd;
    layout_text(atlas, U"a\u4E2D b", 40.0f, 0.0f, 0.0f, odd);
    CHECK(odd.size() == 2);
}

TEST_CASE("SDF atlas from a real font: Cyrillic glyphs with sensible distance values") {
    if (!have_times()) {
        MESSAGE("PT Serif not found, skipping");
        return;
    }
    auto built = build_sdf_atlas(pat::test::game_label_font());
    REQUIRE(built.has_value());
    const SdfAtlas& atlas = built.value();
    CHECK(atlas.width == 1024);
    CHECK(atlas.height >= 64);
    CHECK(atlas.pixels.size() ==
          static_cast<std::size_t>(atlas.width) * static_cast<std::size_t>(atlas.height));
    CHECK(atlas.ascent > 0.0f);

    for (const char32_t cp : {U'A', U'z', U'Ж', U'ё', U'Ё', U'ъ', U'«', U'—', U'7', U' '}) {
        CAPTURE(static_cast<unsigned>(cp));
        const SdfGlyph* g = atlas.find(cp);
        REQUIRE(g != nullptr);
        CHECK(g->advance > 0.0f);
    }
    CHECK(atlas.find(U'\u4E2D') == nullptr);  // not requested

    // A glyph's bitmap has both inside (>128) and outside (<128) values, and its quad lies in the atlas.
    const SdfGlyph* zh = atlas.find(U'Ж');
    REQUIRE(zh != nullptr);
    CHECK(zh->width > 0.0f);
    CHECK(zh->u0 >= 0.0f);
    CHECK(zh->u1 <= 1.0f);
    CHECK(zh->v1 <= 1.0f);
    int inside = 0;
    int outside = 0;
    const int x0 = static_cast<int>(zh->u0 * static_cast<float>(atlas.width) + 0.5f);
    const int y0 = static_cast<int>(zh->v0 * static_cast<float>(atlas.height) + 0.5f);
    for (int y = 0; y < static_cast<int>(zh->height); ++y) {
        for (int x = 0; x < static_cast<int>(zh->width); ++x) {
            const std::uint8_t v =
                atlas.pixels[static_cast<std::size_t>(y0 + y) * static_cast<std::size_t>(atlas.width) +
                             static_cast<std::size_t>(x0 + x)];
            inside += v > 140 ? 1 : 0;
            outside += v < 110 ? 1 : 0;
        }
    }
    CHECK(inside > 50);
    CHECK(outside > 50);

    // Distinct code points are distinct glyphs and the table is sorted.
    for (std::size_t i = 1; i < atlas.glyphs.size(); ++i) {
        CHECK(atlas.glyphs[i - 1].codepoint < atlas.glyphs[i].codepoint);
    }
    CHECK(measure_text(atlas, utf8_to_utf32("Новгородский"), 40.0f) > 150.0f);

    CHECK_FALSE(build_sdf_atlas("C:/does/not/exist.ttf").has_value());
}

TEST_CASE("text layout: letter-spacing widens the line between glyphs only, and to_upper sets capitals") {
    const SdfAtlas atlas = make_block_atlas();
    const std::u32string text = U"Привет";
    // 6 glyphs of 26 px at size 40: 5 gaps of 0.2 em = 8 px each, none after the last glyph.
    CHECK(measure_text(atlas, text, 40.0f, 0.2f) == doctest::Approx(6 * 26.0f + 5 * 8.0f));
    CHECK(measure_text(atlas, text, 20.0f, 0.2f) == doctest::Approx(3 * 26.0f + 5 * 4.0f));
    CHECK(measure_text(atlas, U"П", 40.0f, 0.5f) == doctest::Approx(26.0f));  // a single glyph has no gap
    CHECK(measure_text(atlas, text, 40.0f) == measure_text(atlas, text, 40.0f, 0.0f));

    std::vector<TextQuadGeometry> quads;
    layout_text(atlas, text, 40.0f, 500.0f, 300.0f, quads, 0.2f);
    REQUIRE(quads.size() == 6);
    for (std::size_t i = 1; i < quads.size(); ++i) {
        CHECK(quads[i].x - quads[i - 1].x == doctest::Approx(26.0f + 8.0f));
    }
    const float left = quads.front().x;
    const float right = quads.back().x + quads.back().w;
    CHECK((left + right) * 0.5f == doctest::Approx(500.0f + (32.0f - 26.0f) * 0.5f).epsilon(0.01));

    CHECK(to_upper(U"Новгородская земля, ёж abc") == U"НОВГОРОДСКАЯ ЗЕМЛЯ, ЁЖ ABC");
    CHECK(to_upper(U"№ 7 «Ы»") == U"№ 7 «Ы»");
}

TEST_CASE("SDF atlas: the synthetic city marker is a diamond outline centred on the pen position") {
    if (!have_times()) {
        MESSAGE("PT Serif not found, skipping");
        return;
    }
    SdfAtlasOptions options;
    options.ranges.emplace_back(kMarkerGlyph, kMarkerGlyph);
    options.ranges.emplace_back(kCapitalMarkerGlyph, kCapitalMarkerGlyph);
    auto built = build_sdf_atlas(pat::test::game_label_font(), options);
    REQUIRE(built.has_value());
    const SdfAtlas& atlas = built.value();
    const SdfGlyph* g = atlas.find(kMarkerGlyph);
    REQUIRE(g != nullptr);
    CHECK(g->advance == 0.0f);
    CHECK(g->width == g->height);
    CHECK(g->bearing_x == doctest::Approx(-g->width * 0.5f));
    CHECK(g->bearing_y == doctest::Approx(g->height * 0.5f));
    CHECK(g->u1 <= 1.0f);
    CHECK(g->v1 <= 1.0f);

    const auto sample = [&](const SdfGlyph* glyph, float dx, float dy) {
        const int x0 = static_cast<int>(std::lround(glyph->u0 * static_cast<float>(atlas.width)));
        const int y0 = static_cast<int>(std::lround(glyph->v0 * static_cast<float>(atlas.height)));

        const int x = x0 + static_cast<int>(glyph->width * 0.5f + dx);
        const int y = y0 + static_cast<int>(glyph->height * 0.5f + dy);
        return atlas.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(atlas.width) +
                            static_cast<std::size_t>(x)];
    };
    const auto at = [&](float dx, float dy) { return sample(g, dx, dy); };
    const float half_diagonal = 0.42f * atlas.font_px;
    CHECK(at(0.0f, 0.0f) < 128);                                  // the hollow middle
    CHECK(at(half_diagonal, 0.0f) > 128);                         // the stroke on the right corner
    CHECK(at(-half_diagonal, 0.0f) > 128);                        // ... the left one
    CHECK(at(0.0f, half_diagonal) > 128);                         // ... and the bottom one
    CHECK(at(half_diagonal * 0.5f, half_diagonal * 0.5f) > 128);  // the middle of an edge
    CHECK(at(half_diagonal + 14.0f, 0.0f) < 128);                 // outside, past the stroke

    const auto* star = atlas.find(kCapitalMarkerGlyph);
    REQUIRE(star != nullptr);
    CHECK(star->advance == 0.0f);
    CHECK(star->width == g->width);
    CHECK(star->bearing_x == g->bearing_x);
    CHECK(star->bearing_y == g->bearing_y);
    for (const auto code : {kMarkerGlyph, kCapitalMarkerGlyph}) {
        CHECK(std::count_if(atlas.glyphs.begin(), atlas.glyphs.end(), [code](const SdfGlyph& entry) {
                  return entry.codepoint == code;
              }) == 1);
    }
    const auto on_star = [&](float x, float y) {
        return sample(star, x * atlas.font_px, y * atlas.font_px) > 128;
    };
    CHECK(on_star(0.0f, 0.0f));
    CHECK(on_star(0.0f, -0.34f));
    CHECK_FALSE(on_star(0.0f, 0.34f));
    CHECK_FALSE(on_star(0.0f, -0.52f));
    for (const float side : {-1.0f, 1.0f}) {
        CHECK(on_star(side * 0.34f, -0.10f));
        CHECK(on_star(side * 0.22f, 0.28f));
        CHECK_FALSE(on_star(side * 0.30f, 0.10f));
    }

    SdfAtlasOptions plain;
    plain.marker_glyph = false;
    auto without = build_sdf_atlas(pat::test::game_label_font(), plain);
    REQUIRE(without.has_value());
    CHECK(without.value().find(kMarkerGlyph) == nullptr);
    CHECK(without.value().find(kCapitalMarkerGlyph) == nullptr);
}

// ---------------------------------------------------------------- label placement

TEST_CASE("layout_labels: a country follows its land and stays upright when the ends swap") {
    const auto atlas = make_block_atlas();
    MapLabel country;
    country.id = 200001;
    country.kind = LabelKind::Region;
    country.text = U"Россия";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    country.world_extent = 3.0f;
    country.anchor = {0, 0, 0.5f};
    country.path_start = {-0.46f, -0.2f, 0.5f};
    country.path_end = {0.46f, 0.1f, 0.5f};
    LabelLayoutInput in;
    in.viewport_w = 1280;
    in.viewport_h = 720;
    in.eye = {0, 0, 10};
    in.pixels_per_unit_at_one = 1000;
    const auto style = legible_label_style();
    std::vector<PlacedLabel> out;
    const auto project = [&] { return layout_labels(std::span(&country, 1), in, style, out); };
    project();
    REQUIRE(out.size() == 1);
    const auto first = out[0];
    CHECK(first.curve.cosine > 0.9f);
    CHECK(first.curve.sine < -0.1f);
    CHECK(std::abs(first.curve.rise_px) > 0.5f);
    CHECK(std::abs(first.curve.rise_px) <= first.width_px * 0.085f);
    CHECK(first.width_px < 500.0f);
    CHECK(first.size_px > style.province_max_size);
    std::swap(country.path_start, country.path_end);
    project();
    REQUIRE(out.size() == 1);
    CHECK(out[0].curve.cosine == doctest::Approx(first.curve.cosine));
    CHECK(out[0].curve.sine == doctest::Approx(first.curve.sine));
    CHECK(out[0].curve.rise_px == doctest::Approx(first.curve.rise_px));
    country.path_start.x = -2.0f;
    country.path_end.x = 2.0f;
    CHECK(project().hidden_zoom == 1);
    CHECK(out.empty());
}

TEST_CASE("layout_labels: a capital stays next to its marker and flips at the right edge") {
    const auto atlas = make_block_atlas();
    MapLabel city;
    city.id = 14;
    city.text = U"Москва";
    city.width_per_px = measure_text(atlas, city.text, 1.0f);
    city.anchor = {0, 0, 0.5f};
    city.world_extent = 0.1f;
    city.seat_rank = mapdata::SettlementRank::Capital;
    LabelLayoutInput in;
    in.viewport_w = 1280;
    in.viewport_h = 720;
    in.eye = {0, 0, 10};
    const auto style = legible_label_style();
    std::vector<PlacedLabel> out;
    const auto project = [&] { return layout_labels(std::span(&city, 1), in, style, out); };
    project();
    REQUIRE(out.size() == 1);
    CHECK(out[0].text_y == out[0].y);
    CHECK(out[0].x + out[0].marker_dx == doctest::Approx(640.0f));
    CHECK(out[0].x - out[0].width_px * 0.5f > 640.0f + out[0].marker_px * 0.5f);
    CHECK(out[0].size_px == style.province_max_size);
    CHECK(out[0].alpha == 1.0f);
    city.anchor.x = 0.95f;
    project();
    REQUIRE(out.size() == 1);
    CHECK(out[0].x + out[0].marker_dx == doctest::Approx(1248.0f));
    CHECK(out[0].x + out[0].width_px * 0.5f < 1248.0f - out[0].marker_px * 0.5f);
    city.seat_rank = mapdata::SettlementRank::Town;
    CHECK(project().hidden_zoom == 1);
    CHECK(out.empty());
}

TEST_CASE("layout_labels: realm overview retires even large seats and a selected capital together") {
    const auto atlas = make_block_atlas();
    const auto style = legible_label_style();
    LabelLayoutInput in;
    in.viewport_w = 1920;
    in.viewport_h = 1080;
    in.eye = {0, 0, 10};
    in.content_rect = {0, 0, 1920, 1080};
    std::array<MapLabel, 3> labels{};
    for (auto& label : labels) {
        label.world_extent = 1500.0f;
        label.anchor = {0, 0, 0.5f};
    }
    labels[0].id = 1;
    labels[0].text = U"Москва";
    labels[0].anchor.x = -0.65f;
    labels[0].seat_rank = mapdata::SettlementRank::Capital;
    labels[1].id = 2;
    labels[1].text = U"Обдорский острог";
    labels[1].anchor.x = 0.55f;
    labels[1].seat_rank = mapdata::SettlementRank::Town;
    labels[2].id = 3;
    labels[2].kind = LabelKind::Region;
    labels[2].text = U"РУССКОЕ ЦАРСТВО";
    for (auto& label : labels) {
        label.width_per_px = measure_text(atlas, label.text, 1.0f);
    }
    std::vector<PlacedLabel> out;
    in.highlighted_id = labels[0].id;
    CameraLimits limits;
    limits.max_distance = 1000.0f;
    OrbitCamera camera(limits);
    const auto project = [&](float distance) {
        camera.set_distance(distance);
        in.city_opacity = city_label_opacity(camera);
        return layout_labels(labels, in, style, out);
    };
    project(300.0f);
    REQUIRE(out.size() == 3);
    const auto first = out;
    project(650.0f);
    REQUIRE(out.size() == first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        REQUIRE(out[i].label == first[i].label);
        const float factor = out[i].label->kind == LabelKind::Province ? 0.5f : 1.0f;
        CHECK(out[i].alpha == doctest::Approx(first[i].alpha * factor));
    }
    CHECK(project(1000.0f).hidden_zoom == 2);
    REQUIRE(out.size() == 1);
    CHECK(out.front().label == &labels[2]);
    CHECK_FALSE(label_plate_available(320, 540, in, style));
    in.selected_id = labels[0].id;
    CHECK(project(1000.0f).hidden_selected == 0);
    REQUIRE(out.size() == 1);
    CHECK(out.front().label == &labels[2]);
    in.selected_id = 0;
    project(300.0f);
    CHECK(out.size() == 3);
    CHECK(label_plate_available(320, 540, in, style));
}

TEST_CASE("layout_labels: the geographic overview hides towns before the raw map limit") {
    CameraLimits limits;
    limits.map_width = 8192.0f;
    limits.map_height = 4096.0f;
    limits.min_distance = 18.0f;
    limits.near_style_distance = 60.0f;
    limits.max_distance = 1.1f * limits.map_width;
    limits.limit_gameplay_zoom({1000.0f, 700.0f, 7000.0f, 3500.0f});
    limits.geographic_bounds = {0.0f, 0.0f, limits.map_width, limits.map_height};
    OrbitCamera camera(limits);
    for (const float aspect : {16.0f / 9.0f, 21.0f / 9.0f, 32.0f / 9.0f}) {
        CAPTURE(aspect);
        camera.set_viewport_aspect(aspect);
        camera.set_focus_height(120.0f);
        camera.set_distance(limits.max_distance);
        const float cap = camera.distance();
        REQUIRE(cap < limits.max_distance * 0.52f);
        CHECK(city_label_opacity(camera) == 0.0f);
        camera.set_distance(cap * 0.4f);
        CHECK(city_label_opacity(camera) == 1.0f);
        camera.set_distance(limits.max_distance);
        CHECK(city_label_opacity(camera) == 0.0f);
    }
}

TEST_CASE("layout_labels: zoom decides what is visible, regions first, no overlaps") {
    const SdfAtlas atlas = make_block_atlas();
    std::vector<MapLabel> labels = grid_labels(12, 8, 100.0f, 90.0f, atlas);
    // A few region labels of a much larger extent.
    for (int i = 0; i < 4; ++i) {
        MapLabel r;
        r.id = 1000 + static_cast<std::uint32_t>(i);
        r.kind = LabelKind::Region;
        r.text = utf8_to_utf32("Поволжье");
        r.anchor = {200.0f + static_cast<float>(i) * 250.0f, 400.0f, 0.0f};
        r.world_extent = 350.0f;
        r.width_per_px = measure_text(atlas, r.text, 1.0f);
        labels.push_back(std::move(r));
    }

    CameraLimits lim;
    lim.map_width = 1200;
    lim.map_height = 800;
    lim.min_distance = 30;
    lim.max_distance = 6000;
    OrbitCamera cam(lim);
    cam.set_focus(600, 400);

    LabelStyle style;
    std::vector<PlacedLabel> placed;

    // Far away: provinces are too small to label, regions are not.
    cam.set_distance(5500);
    LabelLayoutStats far_stats = layout_labels(labels, camera_input(cam, 1280, 720), style, placed);
    std::size_t far_provinces = 0;
    for (const PlacedLabel& p : placed) {
        far_provinces += p.label->kind == LabelKind::Province ? 1U : 0U;
    }
    CHECK(far_provinces == 0);
    CHECK(far_stats.hidden_zoom > 50);

    // Close: provinces are labelled, regions have faded out.
    cam.set_distance(320);
    LabelLayoutStats near_stats = layout_labels(labels, camera_input(cam, 1280, 720), style, placed);
    std::size_t near_provinces = 0;
    std::size_t near_regions = 0;
    for (const PlacedLabel& p : placed) {
        near_provinces += p.label->kind == LabelKind::Province ? 1U : 0U;
        near_regions += p.label->kind == LabelKind::Region ? 1U : 0U;
    }
    CHECK(near_provinces > 5);
    CHECK(near_regions == 0);
    CHECK(near_stats.placed == placed.size());

    // At every zoom: no two placed labels overlap and everything stays on screen.
    for (const float distance : {900.0f, 500.0f, 320.0f, 160.0f, 80.0f}) {
        cam.set_distance(distance);
        const LabelLayoutInput in = camera_input(cam, 1280, 720);
        layout_labels(labels, in, style, placed);
        for (std::size_t i = 0; i < placed.size(); ++i) {
            const PlacedLabel& a = placed[i];
            CHECK(a.alpha > 0.0f);
            CHECK(a.size_px >= 10.0f);
            CHECK(a.x + a.width_px * 0.5f >= 0.0f);
            CHECK(a.x - a.width_px * 0.5f <= 1280.0f);
            for (std::size_t j = i + 1; j < placed.size(); ++j) {
                const PlacedLabel& b = placed[j];
                const bool apart_x = std::fabs(a.x - b.x) >= (a.width_px + b.width_px) * 0.5f;
                const bool apart_y = std::fabs(a.y - b.y) >= (a.size_px + b.size_px) * 0.6f;
                CHECK((apart_x || apart_y));
            }
        }
    }

    // Deterministic: the same camera gives the same labels in the same order.
    cam.set_distance(500);
    std::vector<PlacedLabel> again;
    layout_labels(labels, camera_input(cam, 1280, 720), style, placed);
    layout_labels(labels, camera_input(cam, 1280, 720), style, again);
    REQUIRE(placed.size() == again.size());
    for (std::size_t i = 0; i < placed.size(); ++i) {
        CHECK(placed[i].label == again[i].label);
        CHECK(placed[i].x == again[i].x);
    }
}

TEST_CASE(
    "layout_labels: spacing widens regions, cities get a marker, the selected one makes room for its plate") {
    const SdfAtlas atlas = make_block_atlas();
    CameraLimits lim;
    lim.map_width = 1200;
    lim.map_height = 800;
    lim.min_distance = 30;
    lim.max_distance = 6000;
    OrbitCamera cam(lim);
    cam.set_focus(600, 400);
    cam.set_distance(500);
    LabelLayoutInput in = camera_input(cam, 1920, 1080);
    in.font_atlas = &atlas;

    std::vector<MapLabel> labels = grid_labels(1, 1, 100.0f, 90.0f, atlas);
    labels[0].anchor = {600.0f, 400.0f, 0.0f};
    MapLabel region;
    region.id = 900;
    region.kind = LabelKind::Region;
    region.text = utf8_to_utf32("ПОВОЛЖЬЕ");
    // The old x=200 anchor projected left of the framebuffer. This scene tests
    // tracking and the selected plate, so keep the complete region in view.
    region.anchor = {350.0f, 300.0f, 0.0f};
    region.world_extent = 350.0f;
    region.width_per_px = measure_text(atlas, region.text, 1.0f);
    labels.push_back(region);

    const auto of_kind = [](const std::vector<PlacedLabel>& v, LabelKind kind) -> const PlacedLabel* {
        for (const PlacedLabel& p : v) {
            if (p.label->kind == kind) {
                return &p;
            }
        }
        return nullptr;
    };

    std::vector<PlacedLabel> plain;
    layout_labels(labels, in, LabelStyle{}, plain);
    REQUIRE(plain.size() == 2);
    for (const PlacedLabel& p : plain) {
        CHECK(p.marker_px == 0.0f);
        CHECK(p.text_y == p.y);
        CHECK(p.spacing_em == 0.0f);
    }

    const LabelStyle ink = ink_label_style();
    std::vector<PlacedLabel> styled;
    layout_labels(labels, in, ink, styled);
    REQUIRE(styled.size() == 2);
    const PlacedLabel* city = of_kind(styled, LabelKind::Province);
    const PlacedLabel* region_styled = of_kind(styled, LabelKind::Region);
    const PlacedLabel* city_plain = of_kind(plain, LabelKind::Province);
    const PlacedLabel* region_plain = of_kind(plain, LabelKind::Region);
    REQUIRE(city != nullptr);
    REQUIRE(region_styled != nullptr);
    REQUIRE(city_plain != nullptr);
    REQUIRE(region_plain != nullptr);
    check_country_glyphs(*region_plain, atlas, in);
    check_country_glyphs(*region_styled, atlas, in);
    CHECK(city->marker_px == doctest::Approx(city->size_px * ink.marker_em));
    CHECK(city->text_y == doctest::Approx(city->y + city->size_px * ink.marker_dy_em));
    CHECK(city->x == city_plain->x);  // the marker sits on the anchor
    // Regions keep no marker but are tracked wide: the width grows by (glyphs - 1) gaps.
    CHECK(region_styled->marker_px == 0.0f);
    CHECK(region_styled->spacing_em == doctest::Approx(ink.region_spacing_em));
    CHECK(region_styled->width_px ==
          doctest::Approx(region_plain->width_px + 7.0f * ink.region_spacing_em * region_plain->size_px));

    // The selected province: its label is replaced by the UI plate, which other labels must not cover.
    std::vector<PlacedLabel> selected;
    LabelLayoutInput with_selection = in;
    with_selection.selected_id = 1;
    const LabelLayoutStats stats = layout_labels(labels, with_selection, ink, selected);
    CHECK(stats.hidden_selected == 1);
    REQUIRE(selected.size() == 1);
    CHECK(selected[0].label->kind == LabelKind::Region);

    // A neighbour that is clear of the selected label itself but under its plate loses its place.
    const float base_y = city_plain->y;
    labels.push_back(labels[0]);
    labels.back().id = 2;
    // Screen position 45..65 px below the first label: clear of its own text (about 17 px + padding),
    // inside the plate (72 px at a 1080 px high screen).
    float chosen = 0.0f;
    float sy2 = 0.0f;
    for (float dy = -300.0f; dy < 300.0f; dy += 0.25f) {
        const Vec4 clip = in.view_proj * Vec4{600.0f, 400.0f + dy, 0.0f, 1.0f};
        const float sy = (0.5f - clip.y / clip.w * 0.5f) * in.viewport_h;
        if (sy - base_y > 45.0f && sy - base_y < 65.0f) {
            chosen = dy;
            sy2 = sy;
            break;
        }
    }
    REQUIRE(sy2 != 0.0f);
    labels.back().anchor = {600.0f, 400.0f + chosen, 0.0f};
    const auto count_provinces = [&](const LabelLayoutInput& input) {
        std::vector<PlacedLabel> out;
        layout_labels(labels, input, LabelStyle{}, out);
        std::size_t n = 0;
        for (const PlacedLabel& p : out) {
            n += p.label->kind == LabelKind::Province ? 1U : 0U;
        }
        return n;
    };
    REQUIRE(count_provinces(in) == 2);            // without a selection both are drawn
    CHECK(count_provinces(with_selection) == 0);  // label 1 is the plate, label 2 sits under it

    // Far from the plate the neighbour is still drawn.
    for (float dy = -300.0f; dy < 300.0f; dy += 0.25f) {
        const Vec4 clip = in.view_proj * Vec4{600.0f, 400.0f + dy, 0.0f, 1.0f};
        const float sy = (0.5f - clip.y / clip.w * 0.5f) * in.viewport_h;
        if (sy - base_y > 120.0f) {
            labels.back().anchor = {600.0f, 400.0f + dy, 0.0f};
            break;
        }
    }
    CHECK(count_provinces(with_selection) == 1);
}

TEST_CASE("layout_labels: labels behind the camera or off screen are culled, overlaps prefer regions") {
    const SdfAtlas atlas = make_block_atlas();
    CameraLimits lim;
    lim.map_width = 1000;
    lim.map_height = 600;
    lim.min_distance = 30;
    lim.max_distance = 3000;
    OrbitCamera cam(lim);
    cam.set_focus(500, 300);
    cam.set_distance(400);

    std::vector<MapLabel> labels;
    MapLabel province;
    province.id = 1;
    province.kind = LabelKind::Province;
    province.text = utf8_to_utf32("Тульский");
    province.anchor = {500, 300, 0};
    province.world_extent = 200;
    province.width_per_px = measure_text(atlas, province.text, 1.0f);
    labels.push_back(province);
    MapLabel region = province;
    region.id = 2;
    region.kind = LabelKind::Region;
    region.world_extent = 160;  // visible at this distance and drawn on top of the province label
    labels.push_back(region);
    MapLabel far_off = province;
    far_off.id = 3;
    far_off.anchor = {500 + 5000, 300, 0};  // far to the east: outside the screen
    labels.push_back(far_off);
    MapLabel behind = province;
    behind.id = 4;
    behind.anchor = {500, 300 + 5000, 3000};  // behind the camera (which looks north from the south)
    labels.push_back(behind);

    std::vector<PlacedLabel> placed;
    const LabelLayoutStats stats = layout_labels(labels, camera_input(cam, 1280, 720), LabelStyle{}, placed);
    CHECK(stats.hidden_offscreen + stats.hidden_zoom >= 2);
    for (const PlacedLabel& p : placed) {
        CHECK(p.label->id != 3);
        CHECK(p.label->id != 4);
    }
    // Province and region labels collide: only the more important (region) one survives.
    REQUIRE(!placed.empty());
    std::size_t at_centre = 0;
    for (const PlacedLabel& p : placed) {
        at_centre += (std::fabs(p.x - 640.0f) < 40.0f) ? 1U : 0U;
    }
    CHECK(at_centre == 1);
    CHECK(placed.front().label->kind == LabelKind::Region);
}

// ---------------------------------------------------------------- label generation

TEST_CASE("make_test_map_labels: region names are set in capitals") {
    mapdata::GenParams gp;
    gp.width = 256;
    gp.height = 128;
    gp.province_count = 30;
    gp.seed = 3;
    gp.threads = 2;
    const mapdata::MapData map = mapdata::generate_map(gp);
    const TerrainGeometry geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const SdfAtlas atlas = make_block_atlas();
    const MapLabelSet set = make_test_map_labels(map, geometry, picker, atlas);
    std::size_t regions = 0;
    for (const MapLabel& l : set.labels) {
        if (l.kind == LabelKind::Region) {
            ++regions;
            CHECK(l.text == to_upper(l.text));
        }
    }
    CHECK(regions > 0);
}

TEST_CASE("make_test_map_labels: one label per province on its own pixels, plus regions") {
    mapdata::GenParams gp;
    gp.width = 512;
    gp.height = 256;
    gp.province_count = 60;
    gp.seed = 5;
    gp.threads = 2;
    const mapdata::MapData map = mapdata::generate_map(gp);
    const TerrainGeometry geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const SdfAtlas atlas = make_block_atlas();

    const MapLabelSet set = make_test_map_labels(map, geometry, picker, atlas);
    CHECK(set.province_labels == 60);
    CHECK(set.region_labels >= 5);
    CHECK(set.region_labels <= 10);
    CHECK(set.labels.size() == set.province_labels + set.region_labels);

    std::vector<std::uint32_t> ids;
    for (const MapLabel& l : set.labels) {
        ids.push_back(l.id);
        CHECK_FALSE(l.text.empty());
        CHECK(l.width_per_px > 0.0f);
        CHECK(l.world_extent > 0.0f);
        if (l.kind == LabelKind::Province) {
            // The anchor is a pixel of the province itself.
            CHECK(picker.province_at(l.anchor.x, l.anchor.y) == l.id);
        } else {
            CHECK(picker.province_at(l.anchor.x, l.anchor.y) != 0);
        }
    }
    std::sort(ids.begin(), ids.end());
    CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end());  // unique ids
}

TEST_CASE("make_named_map_labels: real Cyrillic province and polity names coexist without invented pairs") {
    mapdata::GenParams params;
    params.width = 256;
    params.height = 128;
    params.province_count = 4;
    params.seed = 3;
    const auto map = mapdata::generate_map(params);
    const HeightfieldPicker picker(map, TerrainGeometry::from_map(map));
    const SdfAtlas atlas = make_block_atlas();
    const std::vector<std::string> provinces{"", "Москва", "Тверской уезд", "", ""};
    const std::vector<std::uint16_t> groups{0, 1, 1, 0, 0};
    const std::vector<std::string> realms{"", "Русское царство"};
    const auto labels = make_named_map_labels(map, picker, atlas, provinces, groups, realms);
    REQUIRE(labels.labels.size() == 3);
    CHECK(labels.province_labels == 2);
    CHECK(labels.region_labels == 1);
    CHECK(labels.labels[0].text == U"Москва");
    CHECK(labels.labels[1].text == U"Тверской уезд");
    CHECK(labels.labels[2].text == U"Русское царство");
    REQUIRE_FALSE(labels.labels[2].alternatives.empty());
    for (const auto& path : labels.labels[2].alternatives) {
        for (int step = 0; step <= 16; ++step) {
            const float t = static_cast<float>(step) / 16.0f;
            const Vec3 point = path.start * ((1.0f - t) * (1.0f - 2.0f * t)) +
                               path.middle * (4.0f * t * (1.0f - t)) + path.end * (t * (2.0f * t - 1.0f));
            const auto province = picker.province_at(point.x, point.y);
            REQUIRE(province < groups.size());
            CHECK(groups[province] == 1);
        }
        CHECK(path.middle.z == doctest::Approx(picker.height_at(path.middle.x, path.middle.y) + 2.0f));
    }
    for (const MapLabel& label : labels.labels) {
        CHECK(label.width_per_px > 0.0f);
        CHECK(picker.province_at(label.anchor.x, label.anchor.y) != 0);
    }
    const auto no_regions = make_named_map_labels(map, picker, atlas, provinces, {}, {});
    CHECK(no_regions.region_labels == 0);
    CHECK(no_regions.labels.size() == 2);
    const auto no_names = make_named_map_labels(map, picker, atlas, {}, groups, {});
    CHECK(no_names.labels.empty());
}

TEST_CASE("layout_labels: a highlighted holding wins overlaps and zoom fading unless its plate replaces it") {
    MapLabel city;
    city.id = 7;
    city.text = U"Москва";
    city.anchor = {0, 0, 0.5f};
    city.world_extent = 10.0f;  // too small for ordinary province labels
    city.width_per_px = 3.0f;
    MapLabel realm = city;
    realm.id = 200001;
    realm.kind = LabelKind::Region;
    realm.text = U"РУССКОЕ ЦАРСТВО";
    realm.world_extent = 100.0f;
    std::vector<MapLabel> labels{realm, city};
    LabelLayoutInput input;
    input.eye = {0, 0, 1.5f};
    input.viewport_w = 1280;
    input.viewport_h = 720;
    input.highlighted_id = city.id;
    std::vector<PlacedLabel> placed;
    layout_labels(labels, input, legible_label_style(), placed);
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].label->id == city.id);
    CHECK(placed[0].alpha == 1.0f);
    CHECK(placed[0].size_px >= 15.0f);
    input.selected_id = city.id;
    const auto stats = layout_labels(labels, input, legible_label_style(), placed);
    CHECK(stats.hidden_selected == 1);
    CHECK(placed.empty());  // the plate's reserved area also excludes the overlapping realm
}

TEST_CASE("map labels: selected plates share the interior anchor of concave province labels") {
    mapdata::MapData map;
    map.width = map.height = 8;
    map.heights.assign(64, 50000);
    map.provinces.assign(64, 0);
    map.materials.assign(64, static_cast<std::uint8_t>(mapdata::Material::Plains));
    // An L-shaped province has its rounded centroid at (2,2), outside its own territory.
    for (std::size_t i = 0; i < 8; ++i) {
        map.provinces[i] = 1;
        map.provinces[i * 8] = 1;
    }
    mapdata::Province province;
    province.id = 1;
    province.area_px = 15;
    province.centroid_x = province.centroid_y = 2;
    province.max_x = province.max_y = 7;
    map.province_list.push_back(province);
    const HeightfieldPicker picker(map, TerrainGeometry::from_map(map));
    const Vec3 anchor = province_label_anchor(map, province, picker);
    CHECK(picker.province_at(2, 2) == 0);
    CHECK(picker.province_at(anchor.x, anchor.y) == province.id);
    const std::vector<std::string> names{"", "Москва"};
    const auto labels = make_province_labels(map, picker, make_block_atlas(), names);
    REQUIRE(labels.labels.size() == 1);
    CHECK(labels.labels[0].anchor.x == anchor.x);
    CHECK(labels.labels[0].anchor.y == anchor.y);
    CHECK(labels.labels[0].anchor.z == anchor.z);

    CameraLimits limits;
    limits.map_width = limits.map_height = 8;
    limits.min_distance = 1;
    limits.max_distance = 40;
    OrbitCamera camera(limits);
    camera.set_focus(anchor.x, anchor.y);
    camera.set_focus_height(picker.height_at(anchor.x, anchor.y));
    camera.set_distance(12);
    auto input = camera_input(camera, 1280, 720);
    const auto plate = project_label_anchor(input.view_proj, anchor, input.viewport_w, input.viewport_h);
    REQUIRE(plate.has_value());
    REQUIRE(
        label_plate_visible(plate->x, plate->y, input.viewport_w, input.viewport_h, legible_label_style()));
    input.selected_id = province.id;
    std::vector<PlacedLabel> placed;
    const auto stats = layout_labels(labels.labels, input, legible_label_style(), placed);
    CHECK(stats.hidden_selected == 1);
    CHECK(placed.empty());
    CHECK_FALSE(project_label_anchor(Mat4::identity(), {0, 0, -0.1f}, 1280, 720).has_value());
    CHECK_FALSE(project_label_anchor(Mat4::identity(), {0, 0, 1.1f}, 1280, 720).has_value());
}

TEST_CASE("layout_labels: edge culling includes the displaced city text and visible marker") {
    LabelLayoutInput input;
    input.viewport_w = 800;
    input.viewport_h = 600;
    input.eye = {0, 0, 10};
    input.pixels_per_unit_at_one = 1000;
    LabelStyle style = legible_label_style();
    style.province_min_size = style.province_max_size = 24;
    MapLabel city;
    city.id = 1;
    city.text = U"Новгород Великий";
    city.world_extent = 100;
    city.width_per_px = 10;
    std::vector<PlacedLabel> placed;
    const auto place_at = [&](float x, float y) {
        city.anchor = {2.0f * x / input.viewport_w - 1.0f, 1.0f - 2.0f * y / input.viewport_h, 0.5f};
        return layout_labels(std::span<const MapLabel>(&city, 1), input, style, placed);
    };
    place_at(400, -26);  // the city marker is above the viewport, but its text is visible
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].text_y > -5);
    CHECK(place_at(400, -80).hidden_offscreen == 1);
    CHECK(placed.empty());
    place_at(400, 604);  // a sliver of the marker is visible although the whole text is below the screen
    REQUIRE(placed.size() == 1);
    CHECK(place_at(400, 620).hidden_offscreen == 1);
    CHECK(placed.empty());

    // A long selected name can still intersect the viewport after its shorter UI plate has left it.
    input.selected_id = input.highlighted_id = city.id;
    city.width_per_px = 20;
    CHECK_FALSE(label_plate_visible(-60, 300, 800, 600, style));  // padding alone cannot hide the name
    CHECK(label_plate_visible(-50, 300, 800, 600, style));
    CHECK_FALSE(label_plate_visible(-100, 300, 800, 600, style));
    const auto fallback = place_at(-100, 300);
    CHECK(fallback.hidden_selected == 0);
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].label->id == city.id);
    CHECK(placed[0].alpha == 1.0f);
}

TEST_CASE("layout_labels: city text marker and underlay fit the free map area") {
    LabelLayoutInput input;
    input.viewport_w = 800;
    input.viewport_h = 600;
    input.content_rect = {80, 80, 800, 564};
    input.eye = {0, 0, 10};
    input.pixels_per_unit_at_one = 1000;
    input.highlighted_id = 1;
    LabelStyle style = legible_label_style();
    style.province_min_size = style.province_max_size = 24;
    MapLabel city;
    city.id = 1;
    city.text = U"Москва";
    city.width_per_px = 8;
    city.world_extent = 100;
    city.seat_rank = mapdata::SettlementRank::Town;
    std::vector<PlacedLabel> placed;
    const auto place_at = [&](float x, float y) {
        city.anchor = {x / 400.0f - 1.0f, 1.0f - y / 300.0f, 0.5f};
        return layout_labels(std::span(&city, 1), input, style, placed);
    };
    place_at(400, 300);
    REQUIRE(placed.size() == 1);
    const float width = placed.front().width_px;
    const std::array<LabelScreenRect, 1> panel{{{450, 80, 800, 564}}};
    input.occlusions = panel;
    place_at(400, 300);
    REQUIRE(placed.size() == 1);
    CHECK(placed.front().x < 400);  // use the other side of the actual town anchor
    CHECK(placed.front().x + placed.front().marker_dx == doctest::Approx(400));
    CHECK(placed.front().width_px == doctest::Approx(width));
    CHECK(placed.front().alpha == 1.0f);
    const std::array<LabelScreenRect, 1> covering_panel{{{160, 80, 640, 564}}};
    input.occlusions = covering_panel;
    CHECK(place_at(400, 300).hidden_offscreen == 1);
    CHECK(placed.empty());
    input.occlusions = {};
    CHECK(place_at(20, 300).hidden_offscreen == 1);
    CHECK(placed.empty());
    CHECK(place_at(400, 558).hidden_offscreen == 1);
    CHECK(placed.empty());
    city.seat_rank.reset();
    place_at(400, 540);
    REQUIRE(placed.size() == 1);
    CHECK(placed.front().text_y < 540);  // marker stays fixed, text moves above it

    // Hiding the HUD removes its reserved area without removing or renaming the city.
    city.seat_rank = mapdata::SettlementRank::Town;
    input.content_rect = {0, 0, 800, 600};
    place_at(20, 300);
    REQUIRE(placed.size() == 1);
    CHECK(placed.front().label->text == U"Москва");
}

TEST_CASE("layout_labels: selected plates and complete country names respect UI bounds") {
    LabelLayoutInput input;
    input.viewport_w = 800;
    input.viewport_h = 600;
    input.content_rect = {80, 80, 800, 564};
    input.eye = {0, 0, 10};
    input.pixels_per_unit_at_one = 1000;
    const auto style = legible_label_style();
    CHECK(label_plate_available(400, 300, input, style));
    CHECK_FALSE(label_plate_available(400, 550, input, style));
    CHECK_FALSE(label_plate_available(100, 300, input, style));
    const std::array<LabelScreenRect, 1> panel{{{300, 100, 700, 500}}};
    input.occlusions = panel;
    CHECK_FALSE(label_plate_available(400, 300, input, style));
    input.occlusions = {};
    MapLabel country;
    country.id = 200001;
    country.kind = LabelKind::Region;
    country.text = U"Русское царство";
    country.width_per_px = 20;
    country.world_extent = 2;
    country.anchor = {0.98f, 0.0f, 0.5f};
    std::vector<PlacedLabel> placed;
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());  // no owned alternate path: never clamp it onto another country's pixels
    input.content_rect = {};
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());  // the framebuffer edge is strict even without an optional HUD rectangle
}

TEST_CASE("layout_labels: clipped country names use an owned subarc or disappear as a whole") {
    const auto atlas = make_block_atlas();
    LabelLayoutInput input;
    input.viewport_w = 800;
    input.viewport_h = 600;
    input.content_rect = {80, 80, 800, 564};
    input.eye = {0, 0, 10};
    input.pixels_per_unit_at_one = 1000;
    input.font_atlas = &atlas;
    auto style = legible_label_style();
    MapLabel country;
    country.id = 200001;
    country.kind = LabelKind::Region;
    country.text = U"Россия";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    country.world_extent = 3;
    float target_x = 620, target_y = 300;
    SUBCASE("right framebuffer edge") {
        country.path_start = screen_anchor(500, 300);
        country.anchor = screen_anchor(740, 300);
        country.path_end = screen_anchor(980, 300);
        country.alternatives = {{screen_anchor(500, 300), screen_anchor(620, 300), screen_anchor(740, 300)}};
    }
    SUBCASE("left HUD edge") {
        country.path_start = screen_anchor(-180, 300);
        country.anchor = screen_anchor(60, 300);
        country.path_end = screen_anchor(300, 300);
        country.alternatives = {{screen_anchor(100, 300), screen_anchor(200, 300), screen_anchor(300, 300)}};
        target_x = 200;
    }
    SUBCASE("top HUD edge and vertical tangent") {
        country.path_start = screen_anchor(400, -130);
        country.anchor = screen_anchor(400, 110);
        country.path_end = screen_anchor(400, 350);
        country.alternatives = {{screen_anchor(400, 150), screen_anchor(400, 250), screen_anchor(400, 350)}};
        target_x = 400;
        target_y = 250;
    }
    SUBCASE("bottom HUD edge and reversed tangent") {
        country.path_start = screen_anchor(400, 780);
        country.anchor = screen_anchor(400, 540);
        country.path_end = screen_anchor(400, 300);
        country.alternatives = {{screen_anchor(400, 540), screen_anchor(400, 420), screen_anchor(400, 300)}};
        target_x = 400;
        target_y = 420;
    }
    SUBCASE("visible side panel") {
        country.path_start = screen_anchor(310, 300);
        country.anchor = screen_anchor(550, 300);
        country.path_end = screen_anchor(790, 300);
        country.alternatives = {{screen_anchor(310, 300), screen_anchor(430, 300), screen_anchor(550, 300)}};
        target_x = 430;
    }
    const std::array<LabelScreenRect, 1> panel{{{600, 100, 800, 500}}};
    if (target_x == 430) {
        input.occlusions = panel;
    }
    std::vector<PlacedLabel> placed;
    layout_labels(std::span(&country, 1), input, style, placed);
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].x == doctest::Approx(target_x));
    CHECK(placed[0].y == doctest::Approx(target_y));
    CHECK(placed[0].label->text == country.text);
    CHECK(std::abs(placed[0].curve.rise_px) > 0);
    CHECK(placed[0].size_px >= style.region_min_size * 0.72f);
    check_country_glyphs(placed[0], atlas, input);
    const auto first = placed[0];
    layout_labels(std::span(&country, 1), input, style, placed);
    REQUIRE(placed.size() == 1);
    CHECK(placed[0].x == first.x);
    CHECK(placed[0].curve.sine == first.curve.sine);
    input.content_rect = {390, 290, 410, 310};
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());
}

TEST_CASE("layout_labels: country alternatives respect highlighted labels and real glyph overhang") {
    auto atlas = make_block_atlas();
    LabelLayoutInput input;
    input.viewport_w = 800;
    input.viewport_h = 600;
    input.content_rect = {80, 80, 800, 564};
    input.eye = {0, 0, 10};
    input.pixels_per_unit_at_one = 1000;
    input.font_atlas = &atlas;
    auto style = legible_label_style();
    style.province_marker = false;
    MapLabel country;
    country.id = 200001;
    country.kind = LabelKind::Region;
    country.text = U"Россия";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    country.world_extent = 3;
    country.path_start = screen_anchor(260, 300);
    country.anchor = screen_anchor(740, 300);
    country.path_end = screen_anchor(1220, 300);
    country.alternatives = {{screen_anchor(500, 300), screen_anchor(620, 300), screen_anchor(740, 300)},
                            {screen_anchor(260, 300), screen_anchor(380, 300), screen_anchor(500, 300)}};
    MapLabel city;
    city.id = 7;
    city.text = U"X";
    city.world_extent = 1;
    city.width_per_px = measure_text(atlas, city.text, 1.0f);
    city.anchor = screen_anchor(620, 300);
    input.highlighted_id = city.id;
    std::vector<MapLabel> labels{country, city};
    std::vector<PlacedLabel> placed;
    layout_labels(labels, input, style, placed);
    REQUIRE(placed.size() == 2);
    CHECK(placed[0].label->id == city.id);
    CHECK(placed[1].label->id == country.id);
    CHECK(placed[1].x == doctest::Approx(380));
    CHECK_FALSE(placed[0].bounds.overlaps(placed[1].bounds));
    check_country_glyphs(placed[1], atlas, input);
    std::reverse(labels.begin(), labels.end());
    layout_labels(labels, input, style, placed);
    REQUIRE(placed.size() == 2);
    CHECK(placed[1].x == doctest::Approx(380));

    input.highlighted_id = 0;
    country.text = U"X";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    country.anchor = screen_anchor(760, 300);
    country.path_start = screen_anchor(560, 300);
    country.path_end = screen_anchor(960, 300);
    country.alternatives.clear();
    auto glyph = std::ranges::find(atlas.glyphs, U'X', &SdfGlyph::codepoint);
    REQUIRE(glyph != atlas.glyphs.end());
    glyph->width = 200;
    glyph->bearing_x = -80;
    glyph->bearing_y = 100;
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());  // advance width fits, but the actual rotated SDF quad does not
    glyph->width = 32;
    glyph->bearing_x = 0;
    glyph->bearing_y = 28;
    layout_labels(std::span(&country, 1), input, style, placed);
    REQUIRE(placed.size() == 1);
    check_country_glyphs(placed.front(), atlas, input);

    country.text = U"   ";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());  // advancing spaces have no drawable glyph rectangles
    country.text = U"X";
    country.width_per_px = measure_text(atlas, country.text, 1.0f);
    atlas.font_px = 0;
    CHECK(layout_labels(std::span(&country, 1), input, style, placed).hidden_offscreen == 1);
    CHECK(placed.empty());
}

// ---------------------------------------------------------------- GPU text

#ifdef _WIN32

namespace {

struct Rgb {
    int r, g, b;
};

Rgb pixel(const std::vector<std::uint8_t>& px, int width, int x, int y) {
    const std::size_t i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    return {px[i], px[i + 1], px[i + 2]};
}

std::unique_ptr<IRenderer> make_renderer(int w, int h) {
    RendererDesc rd;
    rd.size = {w, h};
    rd.software = true;
    auto created = create_renderer(rd);
    REQUIRE(created.has_value());
    return std::move(created).value();
}

}  // namespace

TEST_CASE("SDF text renderer: fill, outline and anti-aliased edges from a distance field") {
    auto renderer = make_renderer(200, 120);
    const SdfAtlas atlas = make_block_atlas();
    auto text = renderer->create_text_renderer(atlas);
    REQUIRE(text.has_value());

    // One glyph tile drawn 2x (64 px) at (50, 20): the square's edge is at 24 px from the tile centre.
    const SdfGlyph* g = atlas.find(U'A');
    REQUIRE(g != nullptr);
    TextQuad q;
    q.geometry = {50, 20, 64, 64, g->u0, g->v0, g->u1, g->v1};
    q.color = {1.0f, 0.0f, 0.0f, 1.0f};
    q.outline = {0.0f, 0.0f, 1.0f, 1.0f};

    REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
    text.value()->draw(std::array{q});
    const auto px = renderer->capture();
    renderer->end_frame();

    const Rgb centre = pixel(px, 200, 82, 52);  // middle of the glyph
    CHECK(centre.r > 240);
    CHECK(centre.b < 20);
    const Rgb halo = pixel(px, 200, 109, 52);  // a few pixels outside the red square's right edge (x = 106)
    CHECK(halo.b > 120);                       // the blue outline
    CHECK(halo.r < 60);
    const Rgb far_out = pixel(px, 200, 190, 110);
    CHECK(far_out.r == 0);
    CHECK(far_out.g == 0);
    CHECK(far_out.b == 0);

    // Scaling the same atlas to half the size keeps the glyph shape (distance fields scale).
    TextQuad small = q;
    small.geometry = {140, 20, 32, 32, g->u0, g->v0, g->u1, g->v1};
    REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
    text.value()->draw(std::array{small});
    const auto px2 = renderer->capture();
    renderer->end_frame();
    CHECK(pixel(px2, 200, 156, 36).r > 240);

    // Drawing nothing is fine, and so is drawing again after other passes.
    REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
    text.value()->draw({});
    renderer->draw_quads(std::array{Quad{0, 0, 10, 10, {0, 1, 0, 1}}});
    text.value()->draw(std::array{q});
    renderer->end_frame();
}

TEST_CASE("MapLabelRenderer: labels are drawn over the map and follow the camera") {
    mapdata::GenParams gp;
    gp.width = 512;
    gp.height = 256;
    gp.province_count = 30;
    gp.seed = 6;
    gp.threads = 2;
    const mapdata::MapData map = mapdata::generate_map(gp);

    auto renderer = make_renderer(1280, 720);
    auto view = renderer->create_map_view(map, {});
    REQUIRE(view.has_value());
    const TerrainGeometry geometry = view.value()->geometry();
    const HeightfieldPicker picker(map, geometry);
    SdfAtlas atlas = make_block_atlas();
    MapLabelSet set = make_test_map_labels(map, geometry, picker, atlas);
    auto labels = MapLabelRenderer::create(*renderer, std::move(atlas), std::move(set));
    REQUIRE(labels.has_value());

    CameraLimits lim;
    lim.map_width = geometry.width;
    lim.map_height = geometry.height;
    lim.min_distance = 40;
    lim.max_distance = 900;
    OrbitCamera cam(lim);
    cam.set_focus(256, 128);
    cam.set_distance(380);

    const auto render = [&](bool with_labels) {
        REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
        MapFrame frame;
        frame.view_proj = cam.view_projection(1280.0f / 720.0f);
        frame.eye = cam.eye();
        frame.zoom_fraction = cam.zoom_fraction();
        view.value()->draw(frame);
        if (with_labels) {
            labels.value()->draw(camera_input(cam, 1280, 720));
        }
        auto px = renderer->capture();
        renderer->end_frame();
        return px;
    };
    const auto without = render(false);
    const auto with = render(true);
    std::size_t different = 0;
    for (std::size_t i = 0; i + 3 < without.size(); i += 4) {
        different += (without[i] != with[i] || without[i + 1] != with[i + 1] || without[i + 2] != with[i + 2])
                         ? 1U
                         : 0U;
    }
    CHECK(different > 500);
    CHECK(!labels.value()->last_placed().empty());

    // Zoomed far out, province labels disappear (regions remain) and the picture changes again.
    cam.set_distance(900);
    (void)render(true);
    std::size_t provinces_far = 0;
    for (const PlacedLabel& p : labels.value()->last_placed()) {
        provinces_far += p.label->kind == LabelKind::Province ? 1U : 0U;
    }
    CHECK(provinces_far < 5);
}

TEST_CASE("MapLabelRenderer: the ink theme sets dark names over a light underlay, cream is the default") {
    const SdfAtlas probe = make_block_atlas();
    MapLabel city;
    city.id = 7;
    city.kind = LabelKind::Province;
    city.text = utf8_to_utf32("Тверь");
    city.anchor = {600.0f, 400.0f, 0.0f};
    city.world_extent = 100.0f;
    city.width_per_px = measure_text(probe, city.text, 1.0f);
    MapLabelSet set;
    set.labels.push_back(city);
    set.province_labels = 1;

    CameraLimits lim;
    lim.map_width = 1200;
    lim.map_height = 800;
    lim.min_distance = 30;
    lim.max_distance = 6000;
    OrbitCamera cam(lim);
    cam.set_focus(600, 400);
    cam.set_distance(450);

    auto renderer = make_renderer(1280, 720);
    auto labels = MapLabelRenderer::create(*renderer, make_block_atlas(), std::move(set));
    REQUIRE(labels.has_value());
    const LabelLayoutInput input = camera_input(cam, 1280, 720);

    const auto draw = [&](const LabelStyle& style, const LabelTheme& theme) {
        REQUIRE(renderer->begin_frame({0.5f, 0.5f, 0.5f, 1}));
        (void)labels.value()->draw(input, style, theme);
        auto px = renderer->capture();
        renderer->end_frame();
        return px;
    };
    const auto centre_of_first_glyph = [&](const PlacedLabel& p, float spacing) {
        std::vector<TextQuadGeometry> g;
        layout_text(
            labels.value()->atlas(), p.label->text, p.size_px, p.x, p.text_y + p.size_px * 0.33f, g, spacing);
        REQUIRE_FALSE(g.empty());
        return std::pair{static_cast<int>(g[0].x + g[0].w * 0.5f), static_cast<int>(g[0].y + g[0].h * 0.5f)};
    };

    // Cream: light letters.
    const auto cream = draw(LabelStyle{}, cream_label_theme());
    REQUIRE(labels.value()->last_placed().size() == 1);
    {
        const PlacedLabel& p = labels.value()->last_placed()[0];
        const auto [x, y] = centre_of_first_glyph(p, 0.0f);
        CHECK(pixel(cream, 1280, x, y).r > 200);
    }

    // Ink: dark letters, a marker of the same ink above them, a light halo around.
    const LabelStyle ink = ink_label_style();
    const auto inked = draw(ink, ink_label_theme());
    REQUIRE(labels.value()->last_placed().size() == 1);
    const PlacedLabel p = labels.value()->last_placed()[0];
    REQUIRE(p.marker_px > 0.0f);
    {
        const auto [x, y] = centre_of_first_glyph(p, ink.province_spacing_em);
        const Rgb letter = pixel(inked, 1280, x, y);
        CHECK(letter.r < 70);
        CHECK(letter.g < 70);
        // The marker tile is centred on the anchor.
        const Rgb marker = pixel(inked, 1280, static_cast<int>(p.x), static_cast<int>(p.y));
        CHECK(marker.r < 70);
        // Beside the marker's square (half-size 12 of a 40 px em) the underlay is lighter than the grey map.
        const int halo_x = static_cast<int>(p.x + 13.0f * p.marker_px / 40.0f);
        CHECK(pixel(inked, 1280, halo_x, static_cast<int>(p.y)).r > 140);
        // Far from any label nothing changed.
        CHECK(pixel(inked, 1280, 5, 5).r == pixel(cream, 1280, 5, 5).r);
    }

    // With the label's province selected, nothing is drawn for it any more.
    LabelLayoutInput selected = input;
    selected.selected_id = 7;
    REQUIRE(renderer->begin_frame({0.5f, 0.5f, 0.5f, 1}));
    const LabelLayoutStats stats = labels.value()->draw(selected, ink, ink_label_theme());
    const auto none = renderer->capture();
    renderer->end_frame();
    CHECK(stats.placed == 0);
    CHECK(stats.hidden_selected == 1);
    CHECK(pixel(none, 1280, static_cast<int>(p.x), static_cast<int>(p.y)).r == pixel(none, 1280, 5, 5).r);
}

TEST_CASE(
    "MapLabelRenderer: ivory towns and ink territories stay distinct on snow forest and political colours") {
    const SdfAtlas atlas = make_block_atlas();
    MapLabel city;
    city.id = 7;
    city.text = U"Тверь";
    city.anchor = {750, 400, 0};
    city.world_extent = 100;
    city.width_per_px = measure_text(atlas, city.text, 1.0f);
    MapLabel region = city;
    region.id = 200001;
    region.kind = LabelKind::Region;
    region.text = U"РУССКОЕ ЦАРСТВО";
    // At x=450 the 69px country name crossed the left edge. Compare complete
    // country/city palettes here; edge rejection has dedicated layout tests.
    region.anchor.x = 500;
    region.world_extent = 200;
    region.width_per_px = measure_text(atlas, region.text, 1.0f);
    MapLabelSet set;
    set.labels = {city, region};
    set.province_labels = set.region_labels = 1;
    CameraLimits limits;
    limits.map_width = 1200;
    limits.map_height = 800;
    OrbitCamera camera(limits);
    camera.set_focus(600, 400);
    camera.set_distance(450);
    auto renderer = make_renderer(1280, 720);
    auto labels = MapLabelRenderer::create(*renderer, make_block_atlas(), std::move(set));
    REQUIRE(labels.has_value());
    LabelLayoutInput input = camera_input(camera, 1280, 720);
    const LabelStyle style = legible_label_style();
    for (const Color background :
         {Color{0.92f, 0.91f, 0.86f, 1}, Color{0.06f, 0.12f, 0.08f, 1}, Color{0.45f, 0.10f, 0.40f, 1}}) {
        REQUIRE(renderer->begin_frame(background));
        labels.value()->draw(input, style, legible_label_theme());
        const auto pixels = renderer->capture();
        renderer->end_frame();
        REQUIRE(labels.value()->last_placed().size() == 2);
        for (const PlacedLabel& placed : labels.value()->last_placed()) {
            std::vector<TextQuadGeometry> geometry;
            layout_text(labels.value()->atlas(),
                        placed.label->text,
                        placed.size_px,
                        placed.x,
                        placed.text_y + placed.size_px * 0.33f,
                        geometry,
                        placed.spacing_em);
            REQUIRE_FALSE(geometry.empty());
            const auto& glyph = geometry.front();
            const int y = static_cast<int>(glyph.y + glyph.h * 0.5f);
            const Rgb fill = pixel(pixels, 1280, static_cast<int>(glyph.x + glyph.w * 0.5f), y);
            const Rgb outline = pixel(pixels,
                                      1280,
                                      static_cast<int>(glyph.x + glyph.w * 0.5f),
                                      static_cast<int>(glyph.y + 2.0f * placed.size_px / 40.0f));
            if (placed.label->kind == LabelKind::Region) {
                check_country_glyphs(placed, labels.value()->atlas(), input);
                CHECK(fill.r < 65);
                CHECK(fill.g < 65);
                CHECK(outline.r > fill.r + 65);
                CHECK(outline.g > fill.g + 65);
            } else {
                CHECK(fill.r > 210);
                CHECK(fill.g > 180);
                CHECK(outline.r < 120);
                CHECK(outline.g < 120);
            }
            if (placed.label->kind == LabelKind::Province && background.r > 0.9f) {
                // Both points lie outside the first glyph. Only the inner one crosses the wash.
                const float start = placed.x - placed.width_px * 0.5f;
                const float margin = placed.size_px * style.province_underlay_em;
                const int line = static_cast<int>(placed.text_y);
                const auto near_text = pixel(pixels, 1280, static_cast<int>(start - margin * 0.25f), line);
                const auto beyond = pixel(pixels, 1280, static_cast<int>(start - margin - 2.0f), line);
                CHECK(near_text.r < 160);
                CHECK(beyond.r > 220);
            }
        }
    }
    input.highlighted_id = city.id;
    REQUIRE(renderer->begin_frame({0.92f, 0.91f, 0.86f, 1}));
    labels.value()->draw(input, style, legible_label_theme());
    const auto selected = renderer->capture();
    renderer->end_frame();
    const auto& first = labels.value()->last_placed().front();
    CHECK(first.label->id == city.id);
    std::vector<TextQuadGeometry> glyphs;
    layout_text(labels.value()->atlas(),
                city.text,
                first.size_px,
                first.x,
                first.text_y + first.size_px * 0.33f,
                glyphs,
                first.spacing_em);
    REQUIRE_FALSE(glyphs.empty());
    CHECK(pixel(selected,
                1280,
                static_cast<int>(glyphs[0].x + glyphs[0].w * 0.5f),
                static_cast<int>(glyphs[0].y + glyphs[0].h * 0.5f))
              .r > 245);
}

TEST_CASE("SDF text renderer: a soft halo fades out instead of ending in a hard outline") {
    auto renderer = make_renderer(200, 120);
    const SdfAtlas atlas = make_block_atlas();
    auto text = renderer->create_text_renderer(atlas);
    REQUIRE(text.has_value());
    const SdfGlyph* g = atlas.find(U'A');
    REQUIRE(g != nullptr);
    TextQuad q;
    q.geometry = {50, 20, 64, 64, g->u0, g->v0, g->u1, g->v1};
    q.color = {0.0f, 0.0f, 0.0f, 1.0f};
    q.outline = {1.0f, 1.0f, 1.0f, 1.0f};

    // The square's right edge is at x = 106. Probe a row of pixels leaving the glyph.
    const auto row = [&](const TextHalo& halo) {
        text.value()->set_halo(halo);
        REQUIRE(renderer->begin_frame({0, 0, 0, 1}));
        text.value()->draw(std::array{q});
        const auto px = renderer->capture();
        renderer->end_frame();
        std::vector<int> r;
        for (int x = 107; x < 130; ++x) {
            r.push_back(pixel(px, 200, x, 52).r);
        }
        return r;
    };
    // The default halo is solid for a few pixels, then ends.
    const std::vector<int> crisp = row(TextHalo{});
    CHECK(crisp[1] > 240);
    CHECK(crisp[20] < 10);
    // A soft halo starts solid, then fades: lighter than black far out, darker than solid in the fade.
    const std::vector<int> soft = row(TextHalo{0.02f, 0.08f});
    CHECK(soft[0] > 200);
    int faded = 0;
    for (const int v : soft) {
        faded += (v > 20 && v < 235) ? 1 : 0;
    }
    CHECK(faded >= 4);  // several pixels of gradient
    int crisp_faded = 0;
    for (const int v : crisp) {
        crisp_faded += (v > 20 && v < 235) ? 1 : 0;
    }
    CHECK(faded > crisp_faded);
    // Restoring the default restores the crisp outline.
    CHECK(row(TextHalo{}) == crisp);
}

#endif  // _WIN32
