// River ribbons (E5-A10): the CPU strip that vs_river lays on the terrain.

#include "pat/engine/river_mesh.hpp"
#include "pat/engine/river_vessels.hpp"
#include "pat/engine/road_traffic.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace pat::engine;
using pat::mapdata::River;
using pat::mapdata::RiverPoint;

TEST_CASE("build_river_mesh: a strip of two vertices per point, smoothed and split, widths by class") {
    River r;
    r.id = 1;
    r.rank = 20;
    r.key = "test";
    // Three points, 16 texels apart, turning by 90 degrees; 1/16 pixel units.
    r.points = {RiverPoint{0, 0, 10}, RiverPoint{16 * 16, 0, 20}, RiverPoint{16 * 16, 16 * 16, 20}};
    const RiverMesh mesh = build_river_mesh(std::vector<River>{r});
    REQUIRE(mesh.vertices.size() % 2 == 0);
    const std::size_t points = mesh.vertices.size() / 2;
    CHECK(points == 16);  // Chaikin: 4 points; the 12, 5.7 and 12 texel segments split into 6 + 3 + 6
    CHECK(mesh.indices.size() == (points - 1) * 6);
    for (const std::uint32_t i : mesh.indices) {
        CHECK(i < mesh.vertices.size());
    }

    const RiverVertex& first = mesh.vertices.front();
    const RiverVertex& last = mesh.vertices.back();
    CHECK(first.x == doctest::Approx(0.0f));  // the ends stay
    CHECK(first.y == doctest::Approx(0.0f));
    CHECK(last.x == doctest::Approx(16.0f));
    CHECK(last.y == doctest::Approx(16.0f));
    CHECK(first.side == -1.0f);
    CHECK(mesh.vertices[1].side == 1.0f);
    CHECK(first.half_width == doctest::Approx(0.5f * river_width_texels(10)));
    CHECK(last.half_width == doctest::Approx(0.5f * river_width_texels(20)));
    CHECK(first.tx == doctest::Approx(1.0f));  // downstream tangent at the source ...
    CHECK(last.ty == doctest::Approx(1.0f));   // ... and at the mouth
    CHECK(first.along == 0.0f);
    CHECK(last.along > 16.0f);  // the corner is cut, but the length stays close to 32
    CHECK(last.along < 32.0f);

    float previous = -1.0f;
    for (std::size_t k = 0; k < points; ++k) {
        const RiverVertex& v = mesh.vertices[2 * k];
        CHECK(v.along >= previous);
        CHECK(std::hypot(v.tx, v.ty) == doctest::Approx(1.0f));
        if (k > 0) {
            const RiverVertex& u = mesh.vertices[2 * (k - 1)];
            CHECK(std::hypot(v.x - u.x, v.y - u.y) <= kRiverMaxSegment + 1e-4f);
        }
        previous = v.along;
    }

    CHECK(build_river_mesh({}).vertices.empty());
    CHECK(river_width_texels(27) == doctest::Approx(3.0f));
}

TEST_CASE("roads mesh: rounded corners stay in checked pixels with unchanged widths and endpoints") {
    pat::mapdata::RoadPolyline road;
    road.points = {{5, 5}, {6, 5}, {6, 6}, {7, 7}};
    const auto source = road.points;
    const auto trail = build_road_mesh(std::span(&road, 1));
    REQUIRE(trail.vertices.size() > road.points.size() * 2);
    REQUIRE(trail.vertices.size() % 2 == 0);
    CHECK(trail.indices.size() == (trail.vertices.size() / 2 - 1) * 6);
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    const auto tract = build_road_mesh(std::span(&road, 1));
    REQUIRE(tract.vertices.size() == trail.vertices.size());
    CHECK(tract.indices == trail.indices);
    CHECK(road.points == source);
    const auto checked_pixel = [&](float x, float y) {
        return std::ranges::any_of(source, [&](const auto p) {
            return std::floor(x) == static_cast<float>(p.x) && std::floor(y) == static_cast<float>(p.y);
        });
    };
    for (std::size_t k = 0; k < trail.vertices.size(); ++k) {
        const auto& t = trail.vertices[k];
        const auto& r = tract.vertices[k];
        CHECK(r.x == t.x);
        CHECK(r.y == t.y);
        CHECK(r.along == t.along);
        CHECK(t.half_width == doctest::Approx(0.22f));
        CHECK(r.half_width == doctest::Approx(0.42f));
        CHECK(t.seed == 0.0f);
        CHECK(r.seed == 1.0f);
        CHECK(t.side == (k % 2 == 0 ? -1.0f : 1.0f));
        CHECK(std::hypot(t.tx, t.ty) == doctest::Approx(1.0f));
        CHECK(checked_pixel(t.x, t.y));
        if (k >= 2 && k % 2 == 0) {
            const auto& previous = trail.vertices[k - 2];
            CHECK(t.along > previous.along);
            CHECK(t.along ==
                  doctest::Approx(previous.along + std::hypot(t.x - previous.x, t.y - previous.y)));
            for (int step = 1; step <= 8; ++step) {
                const float f = static_cast<float>(step) / 8.0f;
                CHECK(checked_pixel(std::lerp(previous.x, t.x, f), std::lerp(previous.y, t.y, f)));
            }
        }
    }
    for (auto index : tract.indices) {
        CHECK(index < tract.vertices.size());
    }
    CHECK(trail.vertices.front().x == 5.5f);
    CHECK(trail.vertices.front().y == 5.5f);
    CHECK(trail.vertices.back().x == 7.5f);
    CHECK(trail.vertices.back().y == 7.5f);
    CHECK(trail.vertices.front().along == 0.0f);
    CHECK(trail.vertices.back().along < 2.0f + std::sqrt(2.0f));
    CHECK(trail.vertices.back().along > std::sqrt(8.0f));
    CHECK(build_road_mesh({}).indices.empty());
    road.points.resize(1);
    CHECK(build_road_mesh(std::span(&road, 1)).indices.empty());
}

TEST_CASE("road crossings mesh: consecutive ford points share a strip between the banks") {
    pat::mapdata::RoadPolyline road;
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    road.points = {{5, 5}, {6, 5}, {7, 6}, {8, 6}, {9, 6}, {10, 6}, {11, 6}, {12, 6}, {13, 6}};
    const auto roads = std::span(&road, 1);
    CHECK(build_road_crossing_mesh(roads).vertices.empty());

    road.fords = {999, 8, 5, 1, 0, 1};
    const auto annotated = road;
    const auto route = build_road_mesh(roads);
    REQUIRE(route.vertices.size() == road.points.size() * 2);
    const auto crossings = build_road_crossing_mesh(roads);
    REQUIRE(crossings.vertices.size() == 16);
    REQUIRE(crossings.indices.size() == 30);

    struct Range {
        std::size_t first;
        std::size_t last;
    };
    constexpr Range kCrossingRanges[] = {{0, 2}, {4, 6}, {7, 8}};
    std::size_t vertex = 0;
    std::size_t index = 0;
    for (const auto [first, last] : kCrossingRanges) {
        const std::size_t base = vertex;
        CHECK(crossings.vertices[base].along == 0.0f);
        for (std::size_t p = first; p <= last; ++p) {
            for (std::size_t side = 0; side < 2; ++side) {
                const RiverVertex& v = crossings.vertices[vertex++];
                const RiverVertex& r = route.vertices[2 * p + side];
                CHECK(v.x == r.x);
                CHECK(v.y == r.y);
                CHECK(v.side == r.side);
                CHECK(v.half_width > r.half_width);
                CHECK(v.seed == 1.0f);
                CHECK(v.along >= 0.0f);
                CHECK(v.along <= 1.0f);
            }
        }
        CHECK(crossings.vertices[vertex - 1].along == 1.0f);
        const std::size_t end_index = index + (last - first) * 6;
        for (; index < end_index; ++index) {
            CHECK(crossings.indices[index] >= base);
            CHECK(crossings.indices[index] < vertex);
        }
    }
    CHECK(crossings.vertices[2].along == doctest::Approx(1.0f / (1.0f + std::sqrt(2.0f))));
    CHECK(road == annotated);

    road.fords = {999};
    CHECK(build_road_crossing_mesh(roads).indices.empty());
    road.points.resize(1);
    road.fords = {0};
    CHECK(build_road_crossing_mesh(roads).vertices.empty());
}

TEST_CASE("roads mesh: junctions and intersecting diagonals stay connected independent of road order") {
    std::vector<pat::mapdata::RoadPolyline> roads(2);
    roads[0].connection.a = 1;
    roads[0].connection.b = 2;
    roads[1].connection.a = 3;
    roads[1].connection.b = 4;
    SUBCASE("a branch meets the middle of a turning road") {
        roads[0].points = {{4, 5}, {5, 5}, {5, 6}};
        roads[1].points = {{5, 5}, {6, 5}};
    }
    SUBCASE("two diagonals meet between pixel centres") {
        roads[0].points = {{4, 5}, {5, 5}, {6, 6}};
        roads[1].points = {{4, 6}, {5, 6}, {6, 5}};
    }
    const auto source = roads;
    const auto mesh = build_road_mesh(roads);
    const auto traffic = layout_road_traffic(roads, {});
    const std::size_t first_vertices = roads[0].points.size() * 2;
    REQUIRE(mesh.vertices.size() == first_vertices + roads[1].points.size() * 2);
    std::size_t vertex = 0;
    for (const auto& road : roads) {
        for (const auto p : road.points) {
            for (std::size_t side = 0; side < 2; ++side) {
                CHECK(mesh.vertices[vertex].x == static_cast<float>(p.x) + 0.5f);
                CHECK(mesh.vertices[vertex].y == static_cast<float>(p.y) + 0.5f);
                ++vertex;
            }
        }
    }
    CHECK(roads == source);
    std::reverse(roads.begin(), roads.end());
    const auto reversed = build_road_mesh(roads);
    REQUIRE(reversed.vertices.size() == mesh.vertices.size());
    const std::size_t second_vertices = reversed.vertices.size() - first_vertices;
    for (std::size_t k = 0; k < mesh.vertices.size(); ++k) {
        const auto& expected = mesh.vertices[k];
        const auto& actual = reversed.vertices[k < first_vertices ? second_vertices + k : k - first_vertices];
        CHECK(actual.x == expected.x);
        CHECK(actual.y == expected.y);
        CHECK(actual.tx == expected.tx);
        CHECK(actual.ty == expected.ty);
        CHECK(actual.along == expected.along);
    }
    const auto reversed_traffic = layout_road_traffic(roads, {});
    CHECK(reversed_traffic.points == traffic.points);
    CHECK(reversed_traffic.sites == traffic.sites);
}

TEST_CASE("roads mesh: sparse corners have a local fillet and keep the original attachments") {
    pat::mapdata::RoadPolyline road;
    road.points = {{5, 5}, {105, 5}, {105, 205}};
    const auto mesh = build_road_mesh(std::span(&road, 1));
    REQUIRE(mesh.vertices.size() > road.points.size() * 2);
    CHECK(mesh.vertices.front().x == 5.5f);
    CHECK(mesh.vertices.front().y == 5.5f);
    CHECK(mesh.vertices.back().x == 105.5f);
    CHECK(mesh.vertices.back().y == 205.5f);
    for (std::size_t k = 2; k + 2 < mesh.vertices.size(); k += 2) {
        CHECK(std::abs(mesh.vertices[k].x - 105.5f) <= 0.45001f);
        CHECK(std::abs(mesh.vertices[k].y - 5.5f) <= 0.45001f);
    }
    CHECK(mesh.vertices.back().along > 299.0f);
    CHECK(mesh.vertices.back().along < 300.0f);
    CHECK(layout_road_traffic(std::span(&road, 1), {}).points.empty());

    road.points = {{5, 5}, {6, 5}, {7, 5}};
    const auto straight = build_road_mesh(std::span(&road, 1));
    REQUIRE(straight.vertices.size() == road.points.size() * 2);
    CHECK(straight.vertices.back().along == 2.0f);
}

TEST_CASE("river vessels: width selects the vessel and each key fixes its traffic independently") {
    const auto river = [](std::uint16_t id, const char* key, std::uint8_t width, int y) {
        return River{id, width, key, {{0, y * 16, width}, {360 * 16, y * 16, width}}};
    };
    const std::vector<River> rivers = {river(1, "volga", 27, 8), river(2, "small", 6, 12)};
    const auto layout = layout_river_vessels(build_river_mesh(rivers), rivers);
    CHECK(layout.sites == layout_river_vessels(build_river_mesh(rivers), rivers).sites);
    for (const auto count : layout.per_kind) {
        CHECK(count > 0);
    }

    const auto wide_only =
        layout_river_vessels(build_river_mesh(std::span(rivers).first(1)), std::span(rivers).first(1));
    std::size_t wide = 0;
    for (const VesselSite& site : layout.sites) {
        REQUIRE(site.first < site.last);
        REQUIRE(site.last < layout.points.size());
        const auto& a = layout.points[site.first];
        const auto& b = layout.points[site.last];
        CHECK(a.y == b.y);
        CHECK(b.along > a.along);
        CHECK(site.speed > 0.0f);
        CHECK(site.phase > 0.0f);
        CHECK(site.phase < 1.0f);
        CHECK(std::abs(site.lane) < 1.0f);
        if (a.y == 8.0f) {
            CHECK(site.kind != VesselKind::Raft);
            REQUIRE(wide < wide_only.sites.size());
            CHECK(site == wide_only.sites[wide++]);
        } else {
            CHECK(site.kind == VesselKind::Raft);
        }
    }
    CHECK(wide == wide_only.sites.size());
    CHECK(layout_river_vessels({}, {}).sites.empty());
}

TEST_CASE("road traffic: tract carts and settlement traffic stay on the checked path") {
    pat::mapdata::RoadPolyline road;
    road.connection.a = 1;
    road.connection.b = 2;
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    for (std::uint32_t x = 0; x <= 30; ++x) {
        road.points.push_back({x, x < 5 ? 2U : 3U});
    }
    using pat::mapdata::SettlementRank;
    const pat::mapdata::SettlementSite settlements[] = {{.province = 1, .rank = SettlementRank::Capital},
                                                        {.province = 2, .rank = SettlementRank::Village}};
    const auto roads = std::span(&road, 1);
    const auto layout = layout_road_traffic(roads, settlements);
    CHECK(layout.sites == layout_road_traffic(roads, settlements).sites);
    REQUIRE(layout.sites.size() == 3);
    CHECK(layout.sites[0].kind == RoadTrafficKind::Cart);
    CHECK(layout.sites[1].kind == RoadTrafficKind::Pedestrians);
    CHECK(layout.sites[2].kind == RoadTrafficKind::Herd);

    const auto ribbon = build_road_mesh(roads);
    REQUIRE(layout.points.size() > road.points.size());
    REQUIRE(ribbon.vertices.size() == layout.points.size() * 2);
    CHECK(layout.points.front().along == 0.0f);
    CHECK(layout.points.front().x == 0.5f);
    CHECK(layout.points.front().y == 2.5f);
    CHECK(layout.points.back().x == 30.5f);
    CHECK(layout.points.back().y == 3.5f);
    for (std::size_t k = 0; k < layout.points.size(); ++k) {
        const auto& point = layout.points[k];
        CHECK(point.x == ribbon.vertices[2 * k].x);
        CHECK(point.y == ribbon.vertices[2 * k].y);
        CHECK(point.along == ribbon.vertices[2 * k].along);
        if (k > 0) {
            const auto& previous = layout.points[k - 1];
            const float length = std::hypot(point.x - previous.x, point.y - previous.y);
            CHECK(point.along == doctest::Approx(previous.along + length));
        }
    }
    for (const auto& site : layout.sites) {
        REQUIRE(site.first < site.last);
        REQUIRE(site.last < layout.points.size());
        CHECK(site.phase >= 0.0f);
        CHECK(site.phase < 1.0f);
        CHECK(site.speed > 0.0f);
        for (std::size_t k = site.first; k <= site.last; ++k) {
            const auto& point = layout.points[k];
            CHECK(std::hypot(point.x - site.x, point.y - site.y) <= site.radius + 1e-5f);
        }
    }
    CHECK(layout.points[layout.sites[1].last].along <= 10.0f);
    CHECK(layout.points[layout.sites[2].first].along >= layout.points.back().along - 7.0f);
    CHECK(layout_road_traffic(roads, {}).sites.size() < layout.sites.size());

    road.connection.kind = pat::mapdata::RoadKind::Trail;
    const auto trail = layout_road_traffic(roads, settlements);
    CHECK(trail.capacities[static_cast<std::size_t>(RoadTrafficKind::Cart)] == 0);
    CHECK(trail.sites.size() == 2);

    road.points[2] = road.points[1];
    CHECK(layout_road_traffic(roads, settlements).sites.empty());
    road.points[2] = {999, 999};
    CHECK(layout_road_traffic(roads, settlements).points.empty());
    CHECK(layout_road_traffic({}, {}).sites.empty());
}

TEST_CASE("road traffic: route sampling is stable across input order and caps both seasons") {
    constexpr auto kRoutes = static_cast<std::uint32_t>(kMaxRoadTrafficInstances) + 64;
    std::vector<pat::mapdata::RoadPolyline> roads(kRoutes);
    for (std::uint32_t i = 0; i < kRoutes; ++i) {
        auto& road = roads[i];
        road.connection.a = static_cast<std::uint16_t>(i + 1);
        road.connection.b = static_cast<std::uint16_t>(i + 2);
        road.connection.kind = pat::mapdata::RoadKind::Tract;
        road.points = {{5, i}, {6, i}};
    }
    const auto layout = layout_road_traffic(roads, {});
    REQUIRE(layout.sites.size() == kMaxRoadTrafficInstances);
    CHECK(layout.capacities[static_cast<std::size_t>(RoadTrafficKind::Cart)] == kMaxRoadTrafficInstances);
    CHECK(layout.capacities[static_cast<std::size_t>(RoadTrafficKind::Sleigh)] == kMaxRoadTrafficInstances);
    CHECK(layout.capacities[static_cast<std::size_t>(RoadTrafficKind::Herd)] == 0);
    CHECK(layout.capacities[static_cast<std::size_t>(RoadTrafficKind::Pedestrians)] == 0);
    CHECK(std::ranges::any_of(layout.sites, [](const auto& site) {
        return site.y >= static_cast<float>(kMaxRoadTrafficInstances);
    }));

    std::reverse(roads.begin(), roads.end());
    const auto reversed = layout_road_traffic(roads, {});
    CHECK(reversed.sites == layout.sites);
    CHECK(reversed.points == layout.points);
}

TEST_CASE("river vessels: procedural indexed models fit their unit footprint") {
    const VesselMeshes meshes = build_vessel_meshes();
    for (std::size_t kind = 0; kind < meshes.meshes.size(); ++kind) {
        const ModelMeshRange& mesh = meshes.meshes[kind];
        CHECK(mesh.index_count > 0);
        CHECK(mesh.index_count % 3 == 0);
        REQUIRE(mesh.first_index + mesh.index_count <= meshes.indices.size());
        const auto end_vertex = kind + 1 == meshes.meshes.size()
                                    ? meshes.vertices.size()
                                    : static_cast<std::size_t>(meshes.meshes[kind + 1].base_vertex);
        for (std::uint32_t i = mesh.first_index; i < mesh.first_index + mesh.index_count; ++i) {
            const auto v = static_cast<std::size_t>(mesh.base_vertex) + meshes.indices[i];
            REQUIRE(v < end_vertex);
            const ModelVertex& vertex = meshes.vertices[v];
            CHECK(std::hypot(vertex.x, vertex.y) <= 1.0f);
            CHECK(vertex.z >= 0.0f);
        }
    }
}
