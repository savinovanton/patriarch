// Rivers for drawing and for imported maps (E5-A10): PGL1 parsing, Natural Earth lines -> RIVR/RVEC,
// drainage rivers of maps without river data, and reading RVEC back from a map file.

#include "pat/mapdata/rivers.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace pat::mapdata;

namespace {

namespace fs = std::filesystem;

template <class T>
int code_of(const pat::core::Result<T, pat::core::Error>& r) {
    return r.has_value() ? 0 : r.error().code;
}

/// 32 x 16 pixels falling to the east; columns from 28 on are sea, a small lake at x 20..22, y 2..4.
PhysicalLayer sloped_layer() {
    PhysicalLayer l;
    l.width = 32;
    l.height = 16;
    l.sea_level = 100;
    l.metres_per_unit_milli = 1000;
    l.heights.resize(l.pixel_count());
    l.water_body.assign(l.pixel_count(), 0);
    l.materials.assign(l.pixel_count(), 3);
    l.water_bodies.push_back(WaterBody{1, WaterKind::sea, 0, 100, 0, "sea"});
    l.water_bodies.push_back(WaterBody{2, WaterKind::lake, 0, 500, 0, "lake"});
    for (std::uint32_t y = 0; y < l.height; ++y) {
        for (std::uint32_t x = 0; x < l.width; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * l.width + x;
            l.heights[i] = static_cast<std::uint16_t>(x >= 28 ? 50 : 1000 - x * 20);
            if (x >= 28) {
                l.water_body[i] = 1;
            } else if (x >= 20 && x <= 22 && y >= 2 && y <= 4) {
                l.water_body[i] = 2;
            }
        }
    }
    return l;
}

std::string line(int n, int rank, const std::vector<std::pair<int, int>>& px, const char* key) {
    std::string s = "L " + std::to_string(n) + " " + std::to_string(rank) + " " + std::to_string(px.size()) +
                    " " + key + "\n";
    for (const auto& [x, y] : px) {
        s += std::to_string(x * 16 + 8) + " " + std::to_string(y * 16 + 8) + "\n";
    }
    return s;
}

bool in_sea(const PhysicalLayer& l, const RiverPoint& p) {
    return l.water_body[static_cast<std::size_t>(p.y / 16) * l.width + static_cast<std::size_t>(p.x / 16)] ==
           1;
}

}  // namespace

TEST_CASE("parse_pgl: lines, keys and points, malformed files are rejected") {
    const std::string text = "PGL1 river 32 16 16 2\n" + line(1, 3, {{1, 1}, {4, 2}}, "volga") +
                             line(2, 9, {{5, 5}, {6, 6}, {7, 7}}, "-");
    auto parsed = parse_pgl(text);
    REQUIRE(parsed.has_value());
    const PglFile& f = parsed.value();
    CHECK(f.kind == "river");
    CHECK(f.width == 32);
    CHECK(f.height == 16);
    REQUIRE(f.lines.size() == 2);
    CHECK(f.lines[0].rank == 3);
    CHECK(f.lines[0].key == "volga");
    CHECK(f.lines[0].xy == std::vector<std::int32_t>{24, 24, 72, 40});
    CHECK(f.lines[1].key == "-");
    CHECK(f.lines[1].xy.size() == 6);

    CHECK(code_of(parse_pgl("PGL2 river 32 16 16 0\n")) == river_import_error::kBadPolylines);
    CHECK(code_of(parse_pgl("PGL1 river 32 16 8 0\n")) == river_import_error::kBadPolylines);
    CHECK(code_of(parse_pgl("PGL1 river 32 16 16 1\n")) == river_import_error::kBadPolylines);
    CHECK(code_of(parse_pgl("PGL1 river 32 16 16 1\nL 1 3 2 Volga\n8 8\n24 24\n")) ==
          river_import_error::kBadPolylines);
    CHECK(code_of(parse_pgl("PGL1 river 32 16 16 1\nL 1 3 2 v\n8 8\n9999 24\n")) ==
          river_import_error::kBadPolylines);
}

TEST_CASE("width_class_of_scalerank: more significant rivers are wider") {
    CHECK(width_class_of_scalerank(1) == 33);
    CHECK(width_class_of_scalerank(3) == 27);
    CHECK(width_class_of_scalerank(10) == 6);
    CHECK(width_class_of_scalerank(200) == 6);
    CHECK(width_class_of_scalerank(0) == 36);
}

TEST_CASE("rivers_from_polylines: joins pieces, orients them downstream and cuts them at the sea") {
    const PhysicalLayer l = sloped_layer();
    // "volga" in two pieces meeting at (12, 8), drawn against each other, the second running into the sea;
    // a nameless brook drawn uphill; a second, separate "volga".
    const std::string text = "PGL1 river 32 16 16 4\n" + line(1, 3, {{12, 8}, {8, 9}, {2, 8}}, "volga") +
                             line(2, 5, {{12, 8}, {20, 8}, {31, 8}}, "volga") +
                             line(3, 9, {{9, 13}, {3, 13}}, "-") + line(4, 9, {{3, 1}, {10, 1}}, "volga");
    auto pgl = parse_pgl(text);
    REQUIRE(pgl.has_value());
    RiverImportReport report;
    auto built = rivers_from_polylines(pgl.value(), l, &report);
    REQUIRE_MESSAGE(built.has_value(), (built.has_value() ? "" : built.error().message));
    const RiverLayer& layer = built.value();
    CHECK(report.lines == 4);
    CHECK(report.chains == 3);
    CHECK(report.rivers == 3);
    CHECK(report.reversed == 1);
    REQUIRE(layer.rivers.size() == 3);

    const River& volga = layer.rivers[0];
    CHECK(volga.key == "volga");
    CHECK(volga.points.front().x == 2 * 16 + 8);  // from the west (upstream) ...
    CHECK(volga.points.back().x < 28 * 16);       // ... to the last land before the sea
    CHECK(volga.points.back().x >= 27 * 16);
    CHECK(volga.points.size() == 5);
    for (std::size_t k = 1; k < volga.points.size(); ++k) {
        CHECK(volga.points[k].width_class >= volga.points[k - 1].width_class);
        CHECK(volga.points[k].x > volga.points[k - 1].x);
    }
    CHECK(volga.points.front().width_class < width_class_of_scalerank(3));  // a free source narrows
    CHECK(volga.rank == volga.points.back().width_class);
    CHECK(volga.rank == width_class_of_scalerank(3));  // the wider piece sets the width downstream

    std::vector<std::string> keys;
    for (const River& r : layer.rivers) {
        keys.push_back(r.key);
        CHECK(std::none_of(
            r.points.begin(), r.points.end(), [&](const RiverPoint& p) { return in_sea(l, p); }));
    }
    CHECK(std::find(keys.begin(), keys.end(), "river") != keys.end());
    CHECK(std::find(keys.begin(), keys.end(), "volga-2") != keys.end());

    // RIVR marks the land the rivers cross (the lake too), never the sea.
    CHECK(layer.rank_raster[8 * 32 + 16] == width_class_of_scalerank(3));
    CHECK(layer.rank_raster[8 * 32 + 29] == 0);
    CHECK(validate_rivers(layer, l).has_value());

    CHECK(code_of(rivers_from_polylines(PglFile{"river", 16, 16, {}}, l)) ==
          river_import_error::kBadPolylines);
}

TEST_CASE("trace_rivers: drainage rivers run downhill to the sea and widen downstream") {
    MapData map;
    map.width = 64;
    map.height = 32;
    map.sea_level = 100;
    map.heights.resize(map.pixel_count());
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::uint32_t x = 0; x < map.width; ++x) {
            const int valley = std::abs(static_cast<int>(y) - 16) * 6;
            map.heights[map.index(x, y)] =
                static_cast<std::uint16_t>(x >= 60 ? 40 : 110 + (59 - static_cast<int>(x)) * 10 + valley);
        }
    }
    RiverTraceParams params;
    params.min_area_px = 30;
    const std::vector<River> rivers = trace_rivers(map, params);
    REQUIRE_FALSE(rivers.empty());
    const auto longest = std::max_element(rivers.begin(), rivers.end(), [](const River& a, const River& b) {
        return a.points.size() < b.points.size();
    });
    const RiverPoint& mouth = longest->points.back();
    CHECK(mouth.x / 16 == 59);  // the last land column, nudged towards the sea
    CHECK(mouth.x % 16 > 8);
    CHECK(std::abs(mouth.y / 16 - 16) <= 1);  // down the valley
    CHECK(longest->points.front().x < mouth.x);
    for (const River& r : rivers) {
        CHECK(r.rank == r.points.back().width_class);
        for (std::size_t k = 1; k < r.points.size(); ++k) {
            CHECK(r.points[k].width_class >= r.points[k - 1].width_class);
            CHECK_FALSE((r.points[k].x == r.points[k - 1].x && r.points[k].y == r.points[k - 1].y));
        }
    }
    CHECK(trace_rivers(map, params) == rivers);  // deterministic

    // A coarse trace of the same map (2x2 cells) still finds the valley.
    params.max_pixels = 512;
    params.min_area_px = 8;
    params.min_length_px = 4;
    const std::vector<River> coarse = trace_rivers(map, params);
    REQUIRE_FALSE(coarse.empty());
    CHECK(std::any_of(coarse.begin(), coarse.end(), [](const River& r) {
        return r.points.back().x / 16 >= 56 && std::abs(r.points.back().y / 16 - 16) <= 2;
    }));
}

TEST_CASE("read_map_rivers: RVEC of a PMD2 set, nothing for PMD1 or a set without rivers") {
    const fs::path maps = fs::path(PATRIARCH_TEST_DATA_DIR) / "maps";
    auto none = read_map_rivers(maps / "v2_lake" / "provinces.pmd");
    REQUIRE(none.has_value());
    CHECK(none.value().empty());
    auto pmd1 = read_map_rivers(maps / "v1_tiny.pmd");
    REQUIRE(pmd1.has_value());
    CHECK(pmd1.value().empty());
    CHECK(code_of(read_map_rivers(maps / "absent.pmd")) != 0);

    auto physical = read_physical_file(maps / "v2_lake" / "physical.pmd");
    REQUIRE(physical.has_value());
    const PhysicalLayer& l = physical.value();
    MapData land;
    land.width = l.width;
    land.height = l.height;
    land.sea_level = l.sea_level;
    land.heights = l.heights;
    land.water_body = l.water_body;
    for (const WaterBody& b : l.water_bodies) {
        land.water_surfaces.push_back(WaterSurface{b.kind != WaterKind::sea, b.surface_level});
    }
    RiverTraceParams params;
    params.min_area_px = 4;
    params.min_length_px = 2;
    NatureLayer nature;
    nature.rivers = RiverLayer{};
    nature.rivers->rank_raster.assign(l.pixel_count(), 0);
    for (River r : trace_rivers(land, params)) {
        // Keep the traced rivers that are valid RVEC (out of the sea) for the round trip.
        const bool wet = std::any_of(r.points.begin(), r.points.end(), [&](const RiverPoint& p) {
            const std::uint16_t id = l.water_body[static_cast<std::size_t>(p.y / 16) * l.width +
                                                  static_cast<std::size_t>(p.x / 16)];
            return id != 0 && l.water(id)->kind != WaterKind::lake;
        });
        if (!wet) {
            r.id = static_cast<std::uint16_t>(nature.rivers->rivers.size() + 1);
            nature.rivers->rivers.push_back(std::move(r));
        }
    }
    REQUIRE_FALSE(nature.rivers->rivers.empty());
    const fs::path file = fs::temp_directory_path() / "patriarch_rivers_read.pmd";
    REQUIRE(write_physical_with_nature_file(file, l, nature).has_value());
    auto back = read_map_rivers(file);
    REQUIRE(back.has_value());
    CHECK(back.value() == nature.rivers->rivers);
    std::error_code ec;
    fs::remove(file, ec);
}
