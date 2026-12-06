// Settlements (E5-A11): the CPU side of the town and village models - meshes, the layout of the settlements
// by rank, the forest clearings, the look by distance, and the settlement sites from the seat table.

#include "pat/content/settlement_sites.hpp"
#include "pat/engine/forest.hpp"
#include "pat/engine/settlements.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_places.hpp"
#include "pat/mapdata/vegetation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace pat::engine;
using pat::mapdata::SettlementRank;
using pat::mapdata::SettlementSite;

namespace {

pat::mapdata::MapData small_map() {
    pat::mapdata::GenParams gp;
    gp.width = 256;
    gp.height = 128;
    gp.province_count = 24;
    gp.seed = 3;
    gp.threads = 2;
    return pat::mapdata::generate_map(gp);
}

/// A settlement of the rank at the anchor of the largest province (a lot of land around).
SettlementSite site_on_land(const pat::mapdata::MapData& map, SettlementRank rank) {
    const auto largest = std::max_element(map.province_list.begin(),
                                          map.province_list.end(),
                                          [](const auto& a, const auto& b) { return a.area_px < b.area_px; });
    const pat::mapdata::PixelPoint a = pat::mapdata::province_anchor(map, *largest);
    SettlementSite s;
    s.x = static_cast<float>(a.x) + 0.5f;
    s.y = static_cast<float>(a.y) + 0.5f;
    s.province = largest->id;
    s.rank = rank;
    s.seed = 12345U;
    return s;
}

std::size_t count_kind(const SettlementLayout& layout, BuildingKind kind) {
    return static_cast<std::size_t>(
        std::count_if(layout.sites.begin(), layout.sites.end(), [kind](const BuildingSite& s) {
            return s.kind == static_cast<float>(kind);
        }));
}

}  // namespace

TEST_CASE("build_settlement_meshes: every kind has a full and a simpler model of its height, and a marker") {
    const SettlementMeshes meshes = build_settlement_meshes();
    REQUIRE_FALSE(meshes.vertices.empty());
    REQUIRE(meshes.vertices.size() < 65536U);  // 16-bit indices
    for (std::size_t m = 0; m < kSettlementMeshCount; ++m) {
        CAPTURE(m);
        const ModelMeshRange& r = meshes.meshes[m];
        REQUIRE(r.index_count > 0);
        CHECK(r.index_count % 3 == 0);
        REQUIRE(r.first_index + r.index_count <= meshes.indices.size());
        float top = -1.0f;
        for (std::uint32_t i = r.first_index; i < r.first_index + r.index_count; ++i) {
            const auto v = static_cast<std::size_t>(r.base_vertex) + meshes.indices[i];
            REQUIRE(v < meshes.vertices.size());
            const ModelVertex& mv = meshes.vertices[v];
            CHECK(std::abs(std::hypot(mv.nx, mv.ny, mv.nz) - 1.0f) < 1e-4f);
            CHECK(mv.part >= 0.0f);
            CHECK(mv.part < static_cast<float>(BuildingMaterial::Count));
            CHECK(mv.z >= -0.61f);  // walls and towers reach below the ground (slopes)
            top = std::max(top, mv.z);
        }
        if (m == kMarkerMesh) {
            CHECK(top == doctest::Approx(1.0f));
        } else if (m % kBuildingLodCount == 0) {
            const float h = kBuildingHeights[m / kBuildingLodCount];
            CHECK(top <= h + 1e-3f);
            CHECK(top >= 0.9f * h);
        }
    }
    for (std::size_t k = 0; k < kBuildingKindCount; ++k) {
        CAPTURE(k);
        CHECK(meshes.meshes[k * kBuildingLodCount + 1].index_count <
              meshes.meshes[k * kBuildingLodCount].index_count);
    }
}

TEST_CASE("layout_settlements: the rank decides what stands there, the same every time") {
    const pat::mapdata::MapData map = small_map();
    const auto lay = [&map](SettlementRank rank) {
        const SettlementSite s = site_on_land(map, rank);
        return layout_settlements(std::span<const SettlementSite>(&s, 1), map, {});
    };
    const SettlementLayout capital = lay(SettlementRank::Capital);
    const SettlementLayout town = lay(SettlementRank::Town);
    const SettlementLayout ostrog = lay(SettlementRank::Ostrog);
    const SettlementLayout sloboda = lay(SettlementRank::Sloboda);
    const SettlementLayout village = lay(SettlementRank::Village);

    CHECK(capital.settlements == 1);
    CHECK(count_kind(capital, BuildingKind::StoneWall) > 0);
    CHECK(count_kind(capital, BuildingKind::StoneTower) > 0);
    CHECK(count_kind(capital, BuildingKind::Cathedral) >= 1);
    CHECK(count_kind(capital, BuildingKind::BellTower) == 1);
    CHECK(count_kind(town, BuildingKind::Palisade) > 0);
    CHECK(count_kind(town, BuildingKind::StoneWall) == 0);
    CHECK(count_kind(town, BuildingKind::Cathedral) == 1);
    CHECK(count_kind(ostrog, BuildingKind::WoodTower) >= 3);
    CHECK(count_kind(ostrog, BuildingKind::TentChurch) >= 1);
    CHECK(count_kind(sloboda, BuildingKind::Palisade) == 0);
    CHECK(count_kind(sloboda, BuildingKind::TentChurch) >= 1);
    CHECK(count_kind(village, BuildingKind::Cathedral) == 0);
    // Bigger settlements have more izbas.
    CHECK(count_kind(capital, BuildingKind::Izba) > count_kind(town, BuildingKind::Izba));
    CHECK(count_kind(town, BuildingKind::Izba) > count_kind(sloboda, BuildingKind::Izba));
    CHECK(count_kind(sloboda, BuildingKind::Izba) > 0);
    // A marker per settlement (not for a village); hamlets around the larger ones.
    CHECK(count_kind(town, static_cast<BuildingKind>(kBuildingKindCount)) == 1);
    CHECK(count_kind(village, static_cast<BuildingKind>(kBuildingKindCount)) == 0);
    CHECK(capital.hamlets > 0);
    CHECK(capital.clearings.size() == 1 + capital.hamlets);
    // The marker knows the tallest building of its settlement.
    const auto marker = std::find_if(
        town.sites.begin(), town.sites.end(), [](const BuildingSite& s) { return s.kind == kMarkerKind; });
    REQUIRE(marker != town.sites.end());
    float tallest = 0.0f;
    for (const BuildingSite& s : town.sites) {
        if (s.kind < kMarkerKind) {
            tallest = std::max(tallest, kBuildingHeights[static_cast<std::size_t>(s.kind)] * s.size);
        }
    }
    CHECK(marker->length == doctest::Approx(tallest));
    CHECK(tallest >= kBuildingHeights[static_cast<std::size_t>(BuildingKind::Cathedral)] * 0.75f);

    // Deterministic, and every building on land; the counts per kind add up.
    const SettlementLayout again = lay(SettlementRank::Capital);
    REQUIRE(again.sites.size() == capital.sites.size());
    CHECK(std::equal(
        again.sites.begin(), again.sites.end(), capital.sites.begin(), [](const auto& a, const auto& b) {
            return a.x == b.x && a.y == b.y && a.turn == b.turn && a.size == b.size && a.kind == b.kind;
        }));
    std::uint32_t total = 0;
    for (const std::uint32_t n : capital.per_kind) {
        total += n;
    }
    CHECK(total == capital.sites.size());
    for (const BuildingSite& s : capital.sites) {
        CHECK(map.is_land(map.index(static_cast<std::uint32_t>(s.x), static_cast<std::uint32_t>(s.y))));
    }
    // Another seed, another plan.
    SettlementSite other = site_on_land(map, SettlementRank::Town);
    other.seed = 777U;
    const SettlementLayout other_town =
        layout_settlements(std::span<const SettlementSite>(&other, 1), map, {});
    CHECK_FALSE(std::equal(other_town.sites.begin(),
                           other_town.sites.end(),
                           town.sites.begin(),
                           town.sites.end(),
                           [](const auto& a, const auto& b) { return a.x == b.x && a.y == b.y; }));
}

TEST_CASE("layout_settlements: buildings keep out of the rivers and off the water") {
    const pat::mapdata::MapData map = small_map();
    const SettlementSite s = site_on_land(map, SettlementRank::Town);
    const SettlementLayout dry = layout_settlements(std::span<const SettlementSite>(&s, 1), map, {});
    RiverVertex river;
    river.x = s.x + 4.0f;  // through the posad
    river.y = s.y;
    river.half_width = 1.5f;
    std::vector<RiverVertex> rivers;
    for (int i = -12; i <= 12; ++i) {
        RiverVertex v = river;
        v.y = s.y + static_cast<float>(i);
        rivers.push_back(v);
    }
    const SettlementLayout wet = layout_settlements(std::span<const SettlementSite>(&s, 1), map, rivers);
    CHECK(wet.sites.size() < dry.sites.size());
    for (const BuildingSite& b : wet.sites) {
        CHECK(std::abs(b.x - river.x) > river.half_width);
    }
    // A settlement in the sea is left out.
    SettlementSite at_sea = s;
    at_sea.x = 0.5f;
    at_sea.y = 0.5f;
    CHECK(layout_settlements(std::span<const SettlementSite>(&at_sea, 1), map, {}).sites.empty());
}

TEST_CASE("clear_forest: no trees inside the clearings, farmland stays") {
    pat::mapdata::MapData map = small_map();
    map.vegetation = pat::mapdata::generate_vegetation(map);
    ForestTexture tex = build_forest_texture(map, {});
    REQUIRE_FALSE(tex.empty());
    std::fill(tex.texels.begin(), tex.texels.end(), 0xFF808080U);
    const SettlementClearing c{40.0f, 40.0f, 6.0f};
    clear_forest(tex, std::span<const SettlementClearing>(&c, 1));
    const auto at = [&tex](float x, float y) {
        return tex.texels[static_cast<std::size_t>(y / static_cast<float>(tex.cell)) * tex.width +
                          static_cast<std::size_t>(x / static_cast<float>(tex.cell))];
    };
    CHECK(at(40.0f, 40.0f) == 0xFF000000U);
    CHECK(at(60.0f, 40.0f) == 0xFF808080U);
}

TEST_CASE("site_look: models near, simple models further, then the marker, which thins out on the overview") {
    constexpr float kPpu = 1000.0f;  // pixels of a texel at distance 1
    BuildingSite izba;
    izba.kind = static_cast<float>(BuildingKind::Izba);
    const SiteLook near = site_look(izba, 20.0f, kPpu);  // 50 px high
    CHECK(near.scale == 1.0f);
    CHECK(near.mesh == 0);
    const SiteLook mid = site_look(izba, 100.0f, kPpu);  // 10 px: the simple model
    CHECK(mid.scale == 1.0f);
    CHECK(mid.mesh == 1);
    CHECK(site_look(izba, 1000.0f, kPpu).scale == 0.0f);  // 1 px: gone

    BuildingSite marker;
    marker.kind = kMarkerKind;
    marker.rank = static_cast<float>(SettlementRank::Town);
    marker.length = 4.0f;
    CHECK(site_look(marker, 100.0f, kPpu).scale == 0.0f);   // the town itself is 40 px: no marker
    const SiteLook far = site_look(marker, 1500.0f, kPpu);  // the tallest building is 2.7 px: marker
    CHECK(far.mesh == kMarkerMesh);
    CHECK(far.scale * kPpu / 1500.0f ==
          doctest::Approx(kMarkerPixels[static_cast<std::size_t>(SettlementRank::Town)]));
    CHECK(site_look(marker, 10000.0f, kPpu).scale == 0.0f);  // a texel is 0.1 px: towns thin out
    marker.rank = static_cast<float>(SettlementRank::Capital);
    CHECK(site_look(marker, 10000.0f, kPpu).scale > 0.0f);  // the capital stays
    marker.rank = static_cast<float>(SettlementRank::Village);
    CHECK(site_look(marker, 2000.0f, kPpu).scale == 0.0f);
}

TEST_CASE("Settlement sites: seats from the table, ranks from the kind and the capital") {
    const char* geojson = R"({"type": "FeatureCollection", "features": [
        {"type": "Feature", "properties": {"region": "x"}, "geometry": {"type": "Polygon", "coordinates": []}},
        {"type": "Feature", "properties": {"key": "p0001", "kind": "town"}, "geometry": {"type": "Point", "coordinates": [37.62, 55.75]}},
        {"type": "Feature", "properties": {"key": "p0002", "kind": "ostrog"}, "geometry": {"type": "Point", "coordinates": [84.9, 56.5]}},
        {"type": "Feature", "properties": {"key": "p0003", "kind": "split"}, "geometry": {"type": "Point", "coordinates": [-170.5, 66.1]}}
    ]})";
    auto parsed = pat::content::parse_seat_points(geojson);
    REQUIRE(parsed.has_value());
    const std::vector<pat::content::SeatPoint>& seats = parsed.value();
    REQUIRE(seats.size() == 3);
    CHECK(seats[0].key == "p0001");
    CHECK(seats[0].kind == pat::content::SeatKind::Town);
    CHECK(seats[0].lon_deg == doctest::Approx(37.62));
    CHECK(seats[1].kind == pat::content::SeatKind::Ostrog);
    CHECK(seats[2].kind == pat::content::SeatKind::Split);
    CHECK(seats[2].lon_deg == doctest::Approx(-170.5));
    CHECK_FALSE(
        pat::content::parse_seat_points(R"({"features": [{"properties": {"key": "a", "kind": "castle"},
        "geometry": {"type": "Point", "coordinates": [1, 2]}}]})")
            .has_value());
    CHECK_FALSE(pat::content::parse_seat_points("[]").has_value());

    const pat::mapdata::MapData map = small_map();
    pat::content::SettlementInputs inputs;
    inputs.seats = seats;
    inputs.capital = "p0002";
    const auto sites = pat::content::build_settlement_sites(map, inputs);  // no projection: the anchors
    REQUIRE(sites.size() == 3);
    CHECK(sites[0].province == 1);
    CHECK(sites[0].rank == SettlementRank::Town);
    CHECK(sites[1].rank == SettlementRank::Capital);
    CHECK(sites[2].rank == SettlementRank::Sloboda);
    for (const SettlementSite& s : sites) {
        CHECK(map.provinces[map.index(static_cast<std::uint32_t>(s.x), static_cast<std::uint32_t>(s.y))] ==
              s.province);
    }
    CHECK(sites[0].seed != sites[1].seed);

    // A map without seats: a settlement in every province, the same every time.
    pat::content::SettlementInputs generated;
    generated.capital = "p0001";
    const auto all = pat::content::build_settlement_sites(map, generated);
    CHECK(all.size() == map.province_list.size());
    CHECK(all[0].rank == SettlementRank::Capital);
    CHECK(all == pat::content::build_settlement_sites(map, generated));
    CHECK(std::count_if(all.begin(), all.end(), [](const SettlementSite& s) {
              return s.rank == SettlementRank::Town;
          }) > 0);
}

TEST_CASE("province_anchor: a pixel of the province, the centroid when it lies inside") {
    const pat::mapdata::MapData map = small_map();
    for (const pat::mapdata::Province& p : map.province_list) {
        const pat::mapdata::PixelPoint a = pat::mapdata::province_anchor(map, p);
        CHECK(map.provinces[map.index(a.x, a.y)] == p.id);
        if (map.provinces[map.index(p.centroid_x, p.centroid_y)] == p.id) {
            CHECK(a == pat::mapdata::PixelPoint{p.centroid_x, p.centroid_y});
        }
    }
}
