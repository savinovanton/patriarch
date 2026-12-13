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

TEST_CASE("roads mesh: checked chain stays at pixel centres and tracts are wider than trails") {
    pat::mapdata::RoadPolyline road;
    road.points = {{5, 5}, {6, 5}, {6, 6}, {7, 7}};
    const auto trail = build_road_mesh(std::span(&road, 1));
    REQUIRE(trail.vertices.size() == road.points.size() * 2);
    CHECK(trail.indices.size() == (road.points.size() - 1) * 6);
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    const auto tract = build_road_mesh(std::span(&road, 1));
    for (std::size_t k = 0; k < road.points.size(); ++k) {
        CHECK(trail.vertices[2 * k].x == static_cast<float>(road.points[k].x) + 0.5f);
        CHECK(trail.vertices[2 * k].y == static_cast<float>(road.points[k].y) + 0.5f);
        CHECK(tract.vertices[2 * k].half_width > trail.vertices[2 * k].half_width);
        CHECK(std::hypot(trail.vertices[2 * k].tx, trail.vertices[2 * k].ty) == doctest::Approx(1.0f));
    }
    for (auto index : tract.indices) {
        CHECK(index < tract.vertices.size());
    }
    CHECK(trail.vertices.front().along == 0.0f);
    CHECK(trail.vertices.back().along == doctest::Approx(2.0f + std::sqrt(2.0f)));
    CHECK(build_road_mesh({}).indices.empty());
    road.points.resize(1);
    CHECK(build_road_mesh(std::span(&road, 1)).indices.empty());
}

TEST_CASE("road crossings mesh: consecutive ford points share a strip between the banks") {
    pat::mapdata::RoadPolyline road;
    road.connection.kind = pat::mapdata::RoadKind::Tract;
    road.points = {{5, 5}, {6, 5}, {7, 6}, {8, 6}, {9, 6}, {10, 6}, {11, 6}, {12, 6}, {13, 6}};
    const auto roads = std::span(&road, 1);
    const auto route = build_road_mesh(roads);
    CHECK(build_road_crossing_mesh(roads).vertices.empty());

    road.fords = {999, 8, 5, 1, 0, 1};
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

    road.fords = {999};
    CHECK(build_road_crossing_mesh(roads).indices.empty());
    road.points.resize(1);
    road.fords = {0};
    CHECK(build_road_crossing_mesh(roads).vertices.empty());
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

    REQUIRE(layout.points.size() == road.points.size());
    CHECK(layout.points.front().along == 0.0f);
    for (std::size_t k = 0; k < layout.points.size(); ++k) {
        const auto& point = layout.points[k];
        CHECK(point.x == static_cast<float>(road.points[k].x) + 0.5f);
        CHECK(point.y == static_cast<float>(road.points[k].y) + 0.5f);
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
