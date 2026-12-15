#include "pat/engine/bird_flocks.hpp"
#include "pat/engine/smoke_mist.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>

using namespace pat::engine;

TEST_CASE("Bird flocks: seasonal habitats and explicit frame time") {
    pat::mapdata::MapData map;
    map.width = 120;
    map.height = 120;
    map.heights.assign(map.pixel_count(), 1200);
    map.water_body.assign(map.pixel_count(), 0);
    map.water_surfaces.push_back({true, 1800});
    for (std::uint32_t y = 56; y < 104; ++y) {
        for (std::uint32_t x = 56; x < 104; ++x) {
            map.water_body[map.index(x, y)] = 1;
        }
    }
    const TerrainGeometry geometry = TerrainGeometry::from_map(map);
    using Rank = pat::mapdata::SettlementRank;
    const std::array towns = {pat::mapdata::SettlementSite{25, 30, 1, Rank::Town, 17},
                              pat::mapdata::SettlementSite{28, 35, 2, Rank::Village, 3},
                              pat::mapdata::SettlementSite{76, 80, 3, Rank::Town, 19}};
    RiverVertex river;
    river.x = 34.0f;
    river.y = 31.0f;
    river.tx = 1.0f;
    river.side = -1.0f;
    river.half_width = 1.0f;
    const auto water = layout_mist_sites(map, std::span(&river, 1));
    const auto layout = layout_bird_flocks(map, geometry, towns, water);
    REQUIRE(layout.towns.size() == 1);
    REQUIRE(layout.water.size() > 1);
    CHECK(layout.towns[0].centre.x == towns[0].x);
    CHECK(layout.water[0].centre.x == river.x);
    CHECK(std::any_of(layout.water.begin(), layout.water.end(), [&](const BirdFlock& flock) {
        return !map.is_land(map.index(static_cast<std::uint32_t>(flock.centre.x),
                                      static_cast<std::uint32_t>(flock.centre.y))) &&
               flock.centre.z > geometry.world_z(1800);
    }));

    std::vector<BirdInstance> birds;
    const Frustum all{};
    const Vec3 eye{60, 60, 20};
    const auto place = [&](float winter, float autumn, float time_s) {
        return place_birds(layout, all, eye, 1200.0f, winter, autumn, 1.0f, time_s, birds);
    };
    CHECK(place(1, 0, 3) == BirdKind::Crow);
    REQUIRE(birds.size() == layout.towns.front().size);
    const auto first = birds;
    CHECK(place(1, 0, 4) == BirdKind::Crow);
    REQUIRE(birds.size() == first.size());
    CHECK(length(birds.front().position - first.front().position) > 0.1f);
    CHECK(birds.front().wing_sine != first.front().wing_sine);
    CHECK(place(1, 0, 3) == BirdKind::Crow);
    CHECK(std::ranges::equal(std::as_bytes(std::span(birds)), std::as_bytes(std::span(first))));

    CHECK(place(0, 0, 3) == BirdKind::Crane);
    REQUIRE(birds.size() > layout.towns.front().size);
    CHECK(std::abs(birds.front().position.x - river.x) < 14.0f);
    CHECK(place(0, 1, 3) == BirdKind::Goose);
    CHECK(place(0.42f, 0, 3) == BirdKind::Goose);
}

TEST_CASE("Bird flocks: frame capacity, culling and draw strength") {
    pat::mapdata::MapData map;
    map.width = 64;
    map.height = 64;
    map.heights.assign(map.pixel_count(), 1200);
    const TerrainGeometry geometry = TerrainGeometry::from_map(map);
    const pat::mapdata::SettlementSite town{32, 32, 1, pat::mapdata::SettlementRank::Town, 4};
    auto layout = layout_bird_flocks(map, geometry, std::span(&town, 1), {});
    REQUIRE(layout.towns.size() == 1);
    const BirdFlock flock = layout.towns.front();
    layout.towns.resize(kMaxBirdInstances, flock);

    std::vector<BirdInstance> birds;
    const Frustum all{};
    const Vec3 near{32, 32, 24};
    constexpr float kPixels = 440.0f;
    (void)place_birds(layout, all, near, kPixels, 1, 0, 1, 0, birds);
    CHECK(birds.size() == kMaxBirdInstances);
    (void)place_birds(layout, all, near, kPixels, 1, 0, 0, 0, birds);
    CHECK(birds.empty());
    (void)place_birds(layout, all, {32, 32, 500}, kPixels, 1, 0, 1, 0, birds);
    CHECK(birds.empty());
    const Frustum elsewhere = Frustum::from_view_proj(Mat4::identity());
    (void)place_birds(layout, elsewhere, near, kPixels, 1, 0, 1, 0, birds);
    CHECK(birds.empty());
}
