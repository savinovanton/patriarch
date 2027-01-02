#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "polity_lettering.hpp"

using namespace pat::engine;
namespace mapdata = pat::mapdata;

namespace {

mapdata::MapData lettering_map(std::uint32_t width = 100, std::uint32_t height = 48) {
    mapdata::MapData map;
    map.width = width;
    map.height = height;
    map.sea_level = 1000;
    map.heights.resize(map.pixel_count());
    map.provinces.resize(map.pixel_count());
    return map;
}

void lettering_rect(mapdata::MapData& map,
                    std::uint32_t x0,
                    std::uint32_t y0,
                    std::uint32_t x1,
                    std::uint32_t y1,
                    std::uint16_t province) {
    for (auto y = y0; y < y1; ++y) {
        for (auto x = x0; x < x1; ++x) {
            map.provinces[map.index(x, y)] = province;
            map.heights[map.index(x, y)] = static_cast<std::uint16_t>(4000 + x * 100 + y * 20);
        }
    }
}

void check_lettering_path(const detail::PolityLettering& lettering,
                          const mapdata::MapData& map,
                          const HeightfieldPicker& picker,
                          std::span<const std::uint16_t> regions,
                          std::uint16_t group) {
    REQUIRE(lettering.area > 0.0f);
    for (const Vec3 p : {lettering.start, lettering.middle, lettering.end}) {
        CHECK(p.z == doctest::Approx(picker.height_at(p.x, p.y) + 2.0f));
    }
    const Vec3 chord_middle = (lettering.start + lettering.end) * 0.5f;
    // Interpolate THROUGH middle, rather than treating it as a quadratic Bezier control.
    for (int step = 0; step <= 1000; ++step) {
        const float t = static_cast<float>(step) / 1000.0f;
        const Vec3 p = lettering.start * (1.0f - t) + lettering.end * t +
                       (lettering.middle - chord_middle) * (4.0f * t * (1.0f - t));
        REQUIRE(p.x >= 0.0f);
        REQUIRE(p.y >= 0.0f);
        REQUIRE(p.x < map.width);
        REQUIRE(p.y < map.height);
        const auto i = map.index(static_cast<std::uint32_t>(p.x), static_cast<std::uint32_t>(p.y));
        REQUIRE(map.is_land(i));
        const auto province = map.provinces[i];
        REQUIRE(province < regions.size());
        CHECK(regions[province] == group);
    }
}

}  // namespace

TEST_CASE("polity lettering: raster ownership and results survive province order and id changes") {
    auto map = lettering_map();
    lettering_rect(map, 4, 8, 29, 30, 1);
    lettering_rect(map, 29, 8, 54, 30, 2);
    lettering_rect(map, 70, 4, 94, 40, 3);  // largest individual province, smaller detached landmass
    map.province_list.resize(3);
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        map.province_list[i].id = static_cast<std::uint16_t>(i + 1);
        map.province_list[i].area_px = i == 2 ? 864 : 550;
    }
    const std::array<std::uint16_t, 4> regions{0, 1, 1, 1};
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto first = detail::polity_lettering(map, picker, regions, 3);
    REQUIRE(first.size() == 3);
    CHECK(first[0].area == 0.0f);
    CHECK(first[2].area == 0.0f);
    CHECK(first[1].area == 1964.0f);
    check_lettering_path(first[1], map, picker, regions, 1);
    for (const Vec3 p : {first[1].start, first[1].middle, first[1].end}) {
        CHECK(p.x < 54.0f);
    }
    std::reverse(map.province_list.begin(), map.province_list.end());
    for (auto& province : map.provinces) {
        if (province == 1) {
            province = 3;
        } else if (province == 3) {
            province = 1;
        }
    }
    const auto second = detail::polity_lettering(map, picker, regions, 3);
    for (std::size_t i = 0; i < first.size(); ++i) {
        CHECK(second[i].area == first[i].area);
        const std::array<Vec3, 3> before{first[i].start, first[i].middle, first[i].end};
        const std::array<Vec3, 3> after{second[i].start, second[i].middle, second[i].end};
        for (std::size_t j = 0; j < before.size(); ++j) {
            CHECK(after[j].x == before[j].x);
            CHECK(after[j].y == before[j].y);
            CHECK(after[j].z == before[j].z);
        }
    }
}

TEST_CASE("polity lettering: elongated narrow contours keep a long owned baseline") {
    auto map = lettering_map(100, 100);
    const std::array<std::uint16_t, 3> regions{0, 1, 2};
    lettering_rect(map, 4, 12, 88, 16, 1);
    lettering_rect(map, 92, 4, 96, 94, 2);
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto paths = detail::polity_lettering(map, picker, regions, 3);
    check_lettering_path(paths[1], map, picker, regions, 1);
    check_lettering_path(paths[2], map, picker, regions, 2);
    CHECK(paths[1].end.x - paths[1].start.x > 70.0f);
    CHECK(std::abs(paths[1].end.y - paths[1].start.y) < 3.0f);
    CHECK(std::abs(paths[2].end.y - paths[2].start.y) > 75.0f);
    CHECK(std::abs(paths[2].end.x - paths[2].start.x) < 3.0f);
}

TEST_CASE("polity lettering: curved territory selects a gentle arc through its own land") {
    auto map = lettering_map();
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::uint32_t x = 8; x < 92; ++x) {
            const float dx = static_cast<float>(x) + 0.5f - 50.0f;
            const float centre = 14.0f + 0.004f * dx * dx;
            if (std::abs(static_cast<float>(y) + 0.5f - centre) <= 2.4f) {
                lettering_rect(map, x, y, x + 1, y + 1, 1);
            }
        }
    }
    const std::array<std::uint16_t, 2> regions{0, 1};
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto paths = detail::polity_lettering(map, picker, regions, 2);
    check_lettering_path(paths[1], map, picker, regions, 1);
    CHECK(paths[1].end.x - paths[1].start.x > 55.0f);
    CHECK(std::abs(paths[1].middle.y - (paths[1].start.y + paths[1].end.y) * 0.5f) > 0.5f);
}

TEST_CASE("polity lettering: one-pixel channels and unowned gaps cannot carry a label") {
    auto map = lettering_map();
    lettering_rect(map, 4, 8, 32, 40, 1);
    lettering_rect(map, 36, 8, 64, 40, 1);
    lettering_rect(map, 32, 23, 36, 24, 1);  // connected by a corridor too thin for lettering
    lettering_rect(map, 65, 8, 90, 40, 1);   // one water column separates this island
    const std::array<std::uint16_t, 2> regions{0, 1};
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto paths = detail::polity_lettering(map, picker, regions, 2);
    check_lettering_path(paths[1], map, picker, regions, 1);
    CHECK((std::max(paths[1].start.x, paths[1].end.x) < 32.0f ||
           std::min(paths[1].start.x, paths[1].end.x) >= 36.0f));
    CHECK(paths[1].middle.x < 64.0f);
    for (int step = 0; step <= 200; ++step) {
        const float t = static_cast<float>(step) / 200.0f;
        const Vec3 chord_middle = (paths[1].start + paths[1].end) * 0.5f;
        const Vec3 p = paths[1].start * (1.0f - t) + paths[1].end * t +
                       (paths[1].middle - chord_middle) * (4.0f * t * (1.0f - t));
        CHECK((p.x < 32.0f || p.x >= 36.0f));
    }
}

TEST_CASE("polity lettering: absent invalid water and unsignable groups stay empty") {
    auto map = lettering_map(12, 12);
    lettering_rect(map, 2, 2, 3, 10, 1);  // only one pixel wide
    lettering_rect(map, 6, 2, 10, 10, 2);
    // A province id over sea-level water does not become land merely through its region mapping.
    for (std::uint32_t y = 6; y < 10; ++y) {
        for (std::uint32_t x = 6; x < 10; ++x) {
            map.provinces[map.index(x, y)] = 3;
            map.heights[map.index(x, y)] = 0;
        }
    }
    const std::array<std::uint16_t, 4> regions{0, 1, 99, 2};
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto paths = detail::polity_lettering(map, picker, regions, 4);
    REQUIRE(paths.size() == 4);
    for (const auto& path : paths) {
        CHECK(path.area == 0.0f);
    }
    CHECK(detail::polity_lettering(map, picker, regions, 0).empty());
    map.provinces.clear();
    const auto malformed = detail::polity_lettering(map, picker, regions, 4);
    REQUIRE(malformed.size() == 4);
    for (const auto& path : malformed) {
        CHECK(path.area == 0.0f);
    }
}

TEST_CASE("polity lettering: province-only fixtures do not require complete surface layers") {
    auto map = lettering_map(48, 24);
    lettering_rect(map, 3, 3, 45, 21, 1);
    const std::array<std::uint16_t, 2> regions{0, 1};
    const auto geometry = TerrainGeometry::from_map(map);
    const HeightfieldPicker picker(map, geometry);
    const auto complete = mapdata::polity_lettering(map, regions, 2);
    REQUIRE(complete[1].area > 0.0f);
    map.heights.clear();
    const auto sparse = mapdata::polity_lettering(map, regions, 2);
    CHECK(sparse[1].area == complete[1].area);
    CHECK(sparse[1].start.x == complete[1].start.x);
    CHECK(sparse[1].middle.y == complete[1].middle.y);
    CHECK(sparse[1].end.x == complete[1].end.x);
    map.heights.resize(1);
    map.water_body.resize(1);
    const auto elevated = detail::polity_lettering(map, picker, regions, 2);
    CHECK(elevated[1].area == complete[1].area);
    CHECK(elevated[1].start.z == 2.0f);
    CHECK(elevated[1].middle.z == 2.0f);
    CHECK(elevated[1].end.z == 2.0f);
}
