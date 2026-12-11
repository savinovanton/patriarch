#include "pat/content/road_network.hpp"
#include "pat/mapdata/roads.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {

using namespace pat;
using namespace pat::mapdata;

MapData road_map(std::uint32_t width = 25, std::uint32_t height = 17) {
    MapData map;
    map.width = width;
    map.height = height;
    map.metres_per_unit_milli = 1000;
    map.heights.assign(map.pixel_count(), 10);
    map.materials.assign(map.pixel_count(), static_cast<std::uint8_t>(Material::Plains));
    map.provinces.assign(map.pixel_count(), 1);
    return map;
}

RoadBuildParams fine_params() {
    RoadBuildParams params;
    params.grid_step = 1;
    params.metres_per_px = 10;
    return params;
}

std::array<RoadConnection, 1> crossing() {
    return {{{1, 2, {1, 8}, {23, 8}, RoadKind::Tract}}};
}

/// Checks the output independently of the search's sampling and terrain cost implementation.
void check_chain(const MapData& map, const RoadPolyline& road, const RoadBuildParams& params) {
    REQUIRE(road.points.size() >= 2);
    CHECK(road.points.front() == road.connection.start);
    CHECK(road.points.back() == road.connection.end);
    for (std::size_t i = 0; i < road.points.size(); ++i) {
        const auto p = road.points[i];
        REQUIRE(p.x < map.width);
        REQUIRE(p.y < map.height);
        CHECK(map.is_land(map.index(p.x, p.y)));
        if (i == 0) {
            continue;
        }
        const auto previous = road.points[i - 1];
        const auto dx = std::abs(static_cast<int>(p.x) - static_cast<int>(previous.x));
        const auto dy = std::abs(static_cast<int>(p.y) - static_cast<int>(previous.y));
        CHECK(std::max(dx, dy) == 1);
        const auto rise_m = std::abs(static_cast<int>(map.heights[map.index(p.x, p.y)]) -
                                     static_cast<int>(map.heights[map.index(previous.x, previous.y)])) *
                            map.metres_per_unit_milli / 1000.0;
        const auto run_m = std::sqrt(static_cast<double>(dx * dx + dy * dy)) * params.metres_per_px;
        CHECK(rise_m * 1000 <= run_m * params.max_grade_pm);
        if (dx != 0 && dy != 0) {
            CHECK(map.is_land(map.index(p.x, previous.y)));
            CHECK(map.is_land(map.index(previous.x, p.y)));
        }
    }
}

}  // namespace

TEST_CASE("roads: deterministic terrain route goes through a land gap, without water shortcuts") {
    auto map = road_map();
    for (std::uint32_t y = 0; y < map.height; ++y) {
        map.heights[map.index(12, y)] = y == 2 ? 10 : 0;
    }
    const auto params = fine_params();
    auto result = build_road_network(map, crossing(), params);
    REQUIRE(result);
    REQUIRE(result.value().roads.size() == 1);
    CHECK(result.value().unrouted.empty());
    const auto& road = result.value().roads.front();
    check_chain(map, road, params);
    CHECK(std::find(road.points.begin(), road.points.end(), PixelPoint{12, 2}) != road.points.end());
    CHECK(road.fords.empty());
    const auto again = build_road_network(map, crossing(), params);
    REQUIRE(again);
    CHECK(again.value() == result.value());
}

TEST_CASE("roads: coarse search samples every pixel and reports a disconnected water barrier") {
    auto map = road_map(65, 33);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        map.heights[map.index(31, y)] = 0;
    }
    const std::array<RoadConnection, 1> connections = {{{1, 2, {3, 16}, {61, 16}, RoadKind::Trail}}};
    auto result = build_road_network(map, connections);
    REQUIRE(result);
    CHECK(result.value().roads.empty());
    REQUIRE(result.value().unrouted.size() == 1);
    CHECK(result.value().unrouted[0].reason == RoadFailure::NoRoute);
}

TEST_CASE("roads: a cliff is avoided, and an impassable cliff is reported") {
    auto map = road_map();
    for (std::uint32_t y = 1; y < map.height; ++y) {
        map.heights[map.index(12, y)] = 100;
    }
    const auto params = fine_params();
    auto result = build_road_network(map, crossing(), params);
    REQUIRE(result);
    REQUIRE(result.value().roads.size() == 1);
    check_chain(map, result.value().roads[0], params);
    CHECK(std::find(result.value().roads[0].points.begin(),
                    result.value().roads[0].points.end(),
                    PixelPoint{12, 0}) != result.value().roads[0].points.end());
    map.heights[map.index(12, 0)] = 100;
    result = build_road_network(map, crossing(), params);
    REQUIRE(result);
    CHECK(result.value().roads.empty());
    REQUIRE(result.value().unrouted.size() == 1);
    CHECK(result.value().unrouted[0].reason == RoadFailure::NoRoute);
}

TEST_CASE("roads: only narrow land river channels are potential fords, never lakes or seas") {
    auto map = road_map();
    std::vector<std::uint8_t> rivers(map.pixel_count(), 0);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        rivers[map.index(12, y)] = y == 2 ? 3 : 30;
    }
    const auto params = fine_params();
    auto result = build_road_network(map, crossing(), params, rivers);
    REQUIRE(result);
    REQUIRE(result.value().roads.size() == 1);
    const auto& road = result.value().roads[0];
    check_chain(map, road, params);
    REQUIRE(road.fords.size() == 1);
    CHECK(road.points[road.fords[0]] == PixelPoint{12, 2});

    // The mask is authoritative: land below sea level is still usable, a lake above it is not.
    map.sea_level = 20;
    map.water_body.assign(map.pixel_count(), 0);
    result = build_road_network(map, crossing(), params, rivers);
    REQUIRE(result);
    REQUIRE(result.value().roads.size() == 1);
    map.water_surfaces.push_back({true, 20});
    for (std::uint32_t y = 0; y < map.height; ++y) {
        map.water_body[map.index(12, y)] = 1;
    }
    result = build_road_network(map, crossing(), params, rivers);
    REQUIRE(result);
    CHECK(result.value().roads.empty());
    REQUIRE(result.value().unrouted.size() == 1);
    CHECK(result.value().unrouted[0].reason == RoadFailure::NoRoute);
}

TEST_CASE("roads: terrain cost prefers a dry detour to bog or forest") {
    for (const auto vegetation : {Vegetation::Bog, Vegetation::Conifer}) {
        auto map = road_map();
        for (auto& density : map.vegetation.density) {
            density.assign(map.pixel_count(), 0);
        }
        auto& density = map.vegetation.density[static_cast<std::size_t>(vegetation)];
        for (std::uint32_t y = 6; y <= 10; ++y) {
            for (std::uint32_t x = 5; x <= 19; ++x) {
                density[map.index(x, y)] = 255;
            }
        }
        auto result = build_road_network(map, crossing(), fine_params());
        REQUIRE(result);
        REQUIRE(result.value().roads.size() == 1);
        const auto& points = result.value().roads[0].points;
        CHECK(std::any_of(points.begin(), points.end(), [](PixelPoint p) { return p.y < 6 || p.y > 10; }));
    }
}

TEST_CASE("roads: invalid input and bounded search do not emit unsafe fallbacks") {
    auto map = road_map();
    auto params = fine_params();
    params.max_expansions = 1;
    auto result = build_road_network(map, crossing(), params);
    REQUIRE(result);
    CHECK(result.value().roads.empty());
    REQUIRE(result.value().unrouted.size() == 1);
    CHECK(result.value().unrouted[0].reason == RoadFailure::SearchLimit);
    auto connections = crossing();
    connections[0].end.x = map.width;
    result = build_road_network(map, connections, params);
    REQUIRE(result);
    REQUIRE(result.value().unrouted.size() == 1);
    CHECK(result.value().unrouted[0].reason == RoadFailure::InvalidEndpoint);
    params.metres_per_px = 0;
    CHECK_FALSE(build_road_network(map, crossing(), params));
    CHECK_FALSE(build_road_network(map, crossing(), {}, std::array<std::uint8_t, 1>{0}));
}

TEST_CASE("roads: content binds keyed tracts, merges neighbouring trails, selects sites deterministically") {
    auto map = road_map();
    map.province_list.resize(3);
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        map.province_list[i].id = static_cast<std::uint16_t>(i + 1);
    }
    map.province_list[0].neighbors = {{2, 1}, {3, 1}};
    map.province_list[1].neighbors = {{1, 1}};
    map.province_list[2].neighbors = {{1, 1}};
    const std::vector<std::string> keys = {"ru-c", "ru-a", "ru-b"};
    std::vector<SettlementSite> sites = {{1.5f, 8.5f, 1, SettlementRank::Village, 0},
                                         {10.5f, 8.5f, 2, SettlementRank::Town, 0},
                                         {23.5f, 8.5f, 3, SettlementRank::Ostrog, 0},
                                         {9.5f, 8.5f, 2, SettlementRank::Village, 0},
                                         {2.5f, 8.5f, 1, SettlementRank::Count, 0}};
    std::vector<sim::army::GraphNode> nodes(3);
    auto built = sim::army::ProvinceGraph::build(
        std::move(nodes), {{0, 1, 10, sim::army::Road::Tract}, {0, 2, 10, sim::army::Road::Tract}});
    REQUIRE(built);
    content::ProvinceGraphContent graph{std::move(built).value(), {"ru_a", "ru_b", "ru_c"}, 0};
    auto result = content::build_road_connections(map, keys, sites, &graph);
    REQUIRE(result);
    REQUIRE(result.value().size() == 3);
    CHECK(result.value()[0] == RoadConnection{1, 2, {1, 8}, {10, 8}, RoadKind::Tract});
    CHECK(result.value()[1] == RoadConnection{1, 3, {1, 8}, {23, 8}, RoadKind::Trail});
    CHECK(result.value()[2] == RoadConnection{2, 3, {10, 8}, {23, 8}, RoadKind::Tract});
    std::reverse(sites.begin(), sites.end());
    auto again = content::build_road_connections(map, keys, sites, &graph);
    REQUIRE(again);
    CHECK(again.value() == result.value());
    auto network = content::build_render_roads(map, keys, sites, &graph, fine_params());
    REQUIRE(network);
    CHECK(network.value().roads.size() == 3);

    sites.erase(std::remove_if(sites.begin(), sites.end(), [](const auto& s) { return s.province == 3; }),
                sites.end());
    result = content::build_road_connections(map, keys, sites, &graph);
    REQUIRE(result);
    CHECK(result.value().size() == 1);
    graph.keys[0] = "absent";
    result = content::build_road_connections(map, keys, sites, &graph);
    REQUIRE(result);
    REQUIRE(result.value().size() == 1);
    CHECK(result.value()[0].kind == RoadKind::Trail);
    CHECK_FALSE(content::build_road_connections(map, std::vector<std::string>{"a"}, sites));
}

TEST_CASE("roads: historical river-centre seats share a legal province bank, without bridging the channel") {
    auto map = road_map();
    map.province_list.resize(3);
    for (std::size_t i = 0; i < map.province_list.size(); ++i) {
        map.province_list[i].id = static_cast<std::uint16_t>(i + 1);
    }
    map.province_list[0].neighbors = {{2, 1}};
    map.province_list[1].neighbors = {{1, 1}, {3, 1}};
    map.province_list[2].neighbors = {{2, 1}};
    std::vector<std::uint8_t> rivers(map.pixel_count(), 0);
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::uint32_t x = 0; x < map.width; ++x) {
            map.provinces[map.index(x, y)] = x < 9 ? 1 : x < 13 ? 2 : 3;
        }
        rivers[map.index(10, y)] = 30;
    }
    const std::vector<SettlementSite> sites = {{1.5f, 8.5f, 1, SettlementRank::Village, 0},
                                               {10.5f, 8.5f, 2, SettlementRank::Town, 0},
                                               {23.5f, 8.5f, 3, SettlementRank::Village, 0}};
    const auto params = fine_params();
    auto connections = content::build_road_connections(map, {}, sites);
    REQUIRE(connections);
    const auto low_level = build_road_network(map, connections.value(), params, rivers);
    REQUIRE(low_level);
    CHECK(low_level.value().roads.empty());
    REQUIRE(low_level.value().unrouted.size() == 2);
    CHECK(low_level.value().unrouted[0].reason == RoadFailure::InvalidEndpoint);
    CHECK(low_level.value().unrouted[1].reason == RoadFailure::InvalidEndpoint);

    auto result = content::build_render_roads(map, {}, sites, nullptr, params, rivers);
    REQUIRE(result);
    REQUIRE(result.value().roads.size() == 1);
    REQUIRE(result.value().unrouted.size() == 1);
    const auto& road = result.value().roads[0];
    check_chain(map, road, params);
    CHECK(road.connection.start == PixelPoint{1, 8});  // valid original endpoint is preserved
    CHECK(road.connection.end == PixelPoint{9, 7});    // closest ring, raster-order tie
    CHECK(map.provinces[map.index(road.connection.end.x, road.connection.end.y)] == 2);
    CHECK(result.value().unrouted[0].connection.start == road.connection.end);
    CHECK(result.value().unrouted[0].reason == RoadFailure::NoRoute);
    CHECK(road.fords.empty());
    for (const auto p : road.points) {
        CHECK(rivers[map.index(p.x, p.y)] == 0);
    }
    CHECK(sites[1].x == 10.5f);  // sites are render inputs, not modified

    // No legal bank in this province: preserve the reported failure rather than snapping elsewhere.
    for (std::size_t i = 0; i < map.pixel_count(); ++i) {
        if (map.provinces[i] == 2) {
            rivers[i] = 30;
        }
    }
    result = content::build_render_roads(map, {}, sites, nullptr, params, rivers);
    REQUIRE(result);
    CHECK(result.value().roads.empty());
    REQUIRE(result.value().unrouted.size() == 2);
    CHECK(result.value().unrouted[0].reason == RoadFailure::InvalidEndpoint);
}
