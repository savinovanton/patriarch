// Settlements (E5-A11): the CPU side of the town and village models - meshes, the layout of the settlements
// by rank, the forest clearings, the look by distance, and the settlement sites from the seat table.

#include "pat/content/city_landmark_content.hpp"
#include "pat/content/settlement_sites.hpp"
#include "pat/engine/forest.hpp"
#include "pat/engine/settlements.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/mapdata/map_places.hpp"
#include "pat/mapdata/vegetation.hpp"
#include "pat/sim/date.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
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

TEST_CASE("build_settlement_meshes: both levels fit their triangle budgets and heights") {
    constexpr std::array<std::array<unsigned, kBuildingLodCount>, kBuildingKindCount> kTriangleBudgets{{
        {36, 16},   // Izba
        {170, 40},  // TentChurch
        {160, 60},  // Church
        {420, 84},  // Cathedral
        {180, 24},  // BellTower
        {56, 20},   // Windmill
        {70, 10},   // StoneWall
        {28, 14},   // StoneTower
        {16, 10},   // Palisade
        {24, 14},   // WoodTower
        {190, 96},  // Outskirts
        {88, 42},   // Watermill
        {46, 26},   // RaisedIzba
        {110, 34},  // WoodChapel
        {276, 64},  // TownCathedral
    }};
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
        } else {
            const std::size_t kind = m / kBuildingLodCount;
            const std::size_t lod = m % kBuildingLodCount;
            const float h = kBuildingHeights[kind];
            CHECK(top <= h + 1e-3f);
            CHECK(top >= 0.9f * h);
            CHECK(r.index_count / 3 <= kTriangleBudgets[kind][lod]);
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
    CHECK(count_kind(town, BuildingKind::TownCathedral) == 1);
    CHECK(count_kind(ostrog, BuildingKind::WoodTower) >= 3);
    CHECK(count_kind(ostrog, BuildingKind::TentChurch) + count_kind(ostrog, BuildingKind::WoodChapel) >= 1);
    CHECK(count_kind(sloboda, BuildingKind::Palisade) == 0);
    CHECK(count_kind(sloboda, BuildingKind::TentChurch) + count_kind(sloboda, BuildingKind::WoodChapel) >= 1);
    CHECK(count_kind(village, BuildingKind::Cathedral) == 0);
    // A long roof must not be placed through a neighbouring house on a bending street.
    const auto home = [](const BuildingSite& s) {
        return s.kind == static_cast<float>(BuildingKind::Izba) ||
               s.kind == static_cast<float>(BuildingKind::RaisedIzba);
    };
    for (const auto& left : village.sites) {
        if (!home(left)) {
            continue;
        }
        for (const auto& right : village.sites) {
            if (&left != &right && home(right)) {
                CHECK(std::hypot(left.x - right.x, left.y - right.y) >=
                      0.59f * (left.size * left.length + right.size * right.length));
            }
        }
    }
    // Bigger settlements have more izbas.
    const auto houses = [](const SettlementLayout& layout) {
        return count_kind(layout, BuildingKind::Izba) + count_kind(layout, BuildingKind::RaisedIzba);
    };
    CHECK(houses(capital) > houses(town));
    CHECK(houses(town) > houses(sloboda));
    CHECK(houses(sloboda) > 0);
    // A marker per settlement (not for a village); hamlets around the larger ones.
    CHECK(count_kind(town, static_cast<BuildingKind>(kBuildingKindCount)) == 1);
    CHECK(count_kind(village, static_cast<BuildingKind>(kBuildingKindCount)) == 0);
    CHECK(capital.hamlets > 0);
    CHECK(capital.clearings.size() == 1 + capital.hamlets + count_kind(capital, BuildingKind::Outskirts));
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

TEST_CASE("layout_settlements: local timber architecture and bank mills are seeded") {
    using pat::mapdata::Material;
    pat::mapdata::MapData map;
    map.width = 128;
    map.height = 128;
    map.heights.assign(map.pixel_count(), 20);
    map.provinces.assign(map.pixel_count(), 1);
    map.materials.assign(map.pixel_count(), static_cast<std::uint8_t>(Material::Steppe));
    const SettlementSite site{64.5f, 64.5f, 1, SettlementRank::Sloboda, 1703};
    const auto lay = [&](std::span<const RiverVertex> rivers = {}) {
        return layout_settlements(std::span(&site, 1), map, rivers);
    };
    const SettlementLayout steppe = lay();
    std::fill(map.materials.begin(), map.materials.end(), static_cast<std::uint8_t>(Material::Forest));
    const SettlementLayout forest = lay();
    CHECK(count_kind(steppe, BuildingKind::RaisedIzba) < count_kind(forest, BuildingKind::RaisedIzba));
    CHECK(count_kind(forest, BuildingKind::TentChurch) >= 1);
    CHECK(count_kind(forest, BuildingKind::Windmill) >= 1);
    CHECK(count_kind(forest, BuildingKind::Watermill) == 0);

    const float river_x = site.x + 5.0f;
    const auto river_tx = static_cast<std::int32_t>(16.0f * river_x);
    const auto river = build_river_mesh(std::array{
        pat::mapdata::River{1, 10, "mill-stream", {{river_tx, 52 * 16, 10}, {river_tx, 77 * 16, 10}}}});
    const SettlementLayout wet = lay(river.vertices);
    REQUIRE(count_kind(wet, BuildingKind::Watermill) >= 1);
    const auto mill = std::find_if(wet.sites.begin(), wet.sites.end(), [](const BuildingSite& s) {
        return s.kind == static_cast<float>(BuildingKind::Watermill);
    });
    REQUIRE(mill != wet.sites.end());
    CHECK(mill->x < river_x - 0.5f * river_width_texels(10));
    CHECK(std::sin(mill->turn) == doctest::Approx(-1.0f));          // Local +y points toward the river.
    CHECK(std::hypot(mill->x - site.x, mill->y - site.y) <= 6.0f);  // Replaces the seat's mill.
    const SettlementLayout again = lay(river.vertices);
    REQUIRE(wet.sites.size() == again.sites.size());
    CHECK(std::memcmp(wet.sites.data(), again.sites.data(), wet.sites.size() * sizeof(BuildingSite)) == 0);

    const std::size_t full = static_cast<std::size_t>(BuildingKind::Watermill) * kBuildingLodCount;
    CHECK(site_look(*mill, 40.0f, 1000.0f).mesh == full);
    const SiteLook mid = site_look(*mill, 100.0f, 1000.0f);
    CHECK(mid.scale > 0.0f);
    CHECK(mid.mesh == full + 1);
    CHECK(site_look(*mill, 1000.0f, 1000.0f).scale == 0.0f);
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

TEST_CASE("dated forest clearings: overlapping edges can be applied and reversed in date order") {
    ForestTexture texture;
    texture.cell = 2;
    texture.width = 8;
    texture.height = 4;
    texture.texels.assign(texture.width * texture.height, 0xAD7F3377U);
    const auto original = texture.texels;
    const std::array ranges = {SettlementLayout::DatedRange{20, 2, {1.0f, 3.0f, 3.0f}},
                               SettlementLayout::DatedRange{50, 5, {5.0f, 3.0f, 3.0f}}};
    const auto rows = dated_forest_rows(texture, ranges);
    REQUIRE_FALSE(rows.empty());
    CHECK(texture.texels == original);
    const auto apply = [&](const DatedForestRow& row, const std::vector<std::uint32_t>& data) {
        REQUIRE(row.y < texture.height);
        REQUIRE(row.x + data.size() <= texture.width);
        std::ranges::copy(data, texture.texels.data() + row.y * texture.width + row.x);
    };
    for (const auto& row : rows) {
        apply(row, row.after);
    }
    const auto shared = texture.width + 1U;
    CHECK(texture.texels[shared] == 0xAD000000U);
    CHECK(texture.texels[texture.width + 3U] == 0xAD000000U);
    CHECK(texture.texels.back() == original.back());
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        if (it->end == 5) {
            apply(*it, it->before);
        }
    }
    CHECK(texture.texels[shared] == 0xAD000000U);
    CHECK(texture.texels[texture.width + 3U] == original[texture.width + 3U]);
    for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
        if (it->end == 2) {
            apply(*it, it->before);
        }
    }
    CHECK(texture.texels == original);
}

TEST_CASE("settlement atlas: close models replace the compact mesh only at their screen threshold") {
    const auto compact = build_settlement_meshes();
    const auto atlas = build_settlement_meshes(true);
    REQUIRE(compact.meshes.size() == kSettlementMeshCount);
    REQUIRE(atlas.meshes.size() == kSettlementDrawCount);
    REQUIRE(atlas.vertices.size() > compact.vertices.size());
    CHECK(std::memcmp(atlas.vertices.data(),
                      compact.vertices.data(),
                      compact.vertices.size() * sizeof(ModelVertex)) == 0);
    REQUIRE(atlas.indices.size() > compact.indices.size());
    CHECK(std::equal(compact.indices.begin(), compact.indices.end(), atlas.indices.begin()));

    std::array<bool, kSettlementDrawCount> used{};
    for (std::size_t k = 0; k < kBuildingKindCount; ++k) {
        CAPTURE(k);
        BuildingSite site;
        site.kind = static_cast<float>(k);
        const auto level = building_detail(static_cast<BuildingKind>(k));
        const auto full = k * kBuildingLodCount;
        if (level.mesh == 0) {
            CHECK(site_look(site, 1.0f, 1000.0f, true).mesh == full);
            continue;
        }
        REQUIRE(level.mesh >= kSettlementMeshCount);
        REQUIRE(level.mesh < atlas.meshes.size());
        CHECK_FALSE(used[level.mesh]);
        used[level.mesh] = true;
        REQUIRE(level.min_pixels > kBuildingLodPixels);
        const float h = kBuildingHeights[k];
        CHECK(site_look(site, h, level.min_pixels + 0.1f).mesh == full);
        CHECK(site_look(site, h, level.min_pixels - 0.1f, true).mesh == full);
        CHECK(site_look(site, h, level.min_pixels + 0.1f, true).mesh == level.mesh);
        site.size = 0.5f;
        CHECK(site_look(site, h, level.min_pixels + 0.1f, true).mesh != level.mesh);

        const ModelMeshRange& range = atlas.meshes[level.mesh];
        REQUIRE(range.index_count > atlas.meshes[full].index_count);
        REQUIRE(range.first_index + range.index_count <= atlas.indices.size());
        const auto end = level.mesh + 1 == atlas.meshes.size()
                             ? atlas.vertices.size()
                             : static_cast<std::size_t>(atlas.meshes[level.mesh + 1].base_vertex);
        float top = 0.0f;
        for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
            const auto vi = static_cast<std::size_t>(range.base_vertex) + atlas.indices[i];
            REQUIRE(vi < end);
            top = std::max(top, atlas.vertices[vi].z);
        }
        CHECK(top == doctest::Approx(h));
    }
    CHECK(std::count(used.begin(), used.end(), true) == 9);
}

TEST_CASE("site_look: models near, simple models further, then the marker, which thins out on the overview") {
    constexpr float kPpu = 1000.0f;  // pixels of a texel at distance 1
    BuildingSite izba;
    izba.kind = static_cast<float>(BuildingKind::Izba);
    const SiteLook near = site_look(izba, 20.0f, kPpu);  // 50 px high
    CHECK(near.scale == 1.0f);
    CHECK(near.mesh == 0);
    CHECK(site_look(izba, 55.0f, kPpu, true).mesh == 0);  // compact model between the two transitions
    const SiteLook mid = site_look(izba, 100.0f, kPpu);   // 10 px: the simple model
    CHECK(mid.scale == 1.0f);
    CHECK(mid.mesh == 1);
    CHECK(site_look(izba, 1000.0f, kPpu).scale > 0.0f);   // 1 px: the roof is emerging
    CHECK(site_look(izba, 1250.0f, kPpu).scale == 0.0f);  // 0.8 px: gone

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

TEST_CASE("site_look: roofs of every settlement emerge on one smooth projected-size curve") {
    constexpr float ppu = 1000.0f;
    for (const auto kind : {BuildingKind::Izba, BuildingKind::RaisedIzba}) {
        for (const auto rank : {SettlementRank::Village,
                                SettlementRank::Sloboda,
                                SettlementRank::Ostrog,
                                SettlementRank::Town,
                                SettlementRank::Capital}) {
            BuildingSite site;
            site.kind = static_cast<float>(kind);
            site.rank = static_cast<float>(rank);
            const auto look = [&](float pixels, bool detail = false) {
                return site_look(site, ppu / pixels, ppu, detail);
            };
            CHECK(look(0.8f).scale == 0.0f);
            CHECK(look(1.5f).scale == doctest::Approx(0.5f));
            CHECK(look(2.2f).scale == 1.0f);
            float previous = 0.0f;
            for (int step = 0; step <= 64; ++step) {
                const float pixels = kBuildingFadePixels * (0.30f + 0.40f * static_cast<float>(step) / 64.0f);
                const auto current = look(pixels);
                CHECK(current.scale >= previous - 0.00001f);
                CHECK(current.scale <= 1.0f);
                CHECK(current.scale - previous < 0.025f);
                CHECK(current.mesh == static_cast<std::size_t>(kind) * kBuildingLodCount + 1);
                previous = current.scale;
            }
            // There is no model inflation or change to the normal near/detail view.
            for (const float pixels : {4.5f, 10.0f, 25.0f, 50.0f}) {
                const auto current = look(pixels, true);
                site.rank = static_cast<float>(SettlementRank::Village);
                const auto original = look(pixels, true);
                CHECK(current.scale == original.scale);
                CHECK(current.mesh == original.mesh);
                site.rank = static_cast<float>(rank);
            }
            // Neither the sentinel nor a missing/invalid rank is a settlement.
            for (const float invalid_rank : {-1.0f, static_cast<float>(SettlementRank::Count)}) {
                site.rank = invalid_rank;
                CHECK(look(2.2f).scale == 0.0f);
                CHECK(look(3.75f).scale == doctest::Approx(0.5f));
            }
        }
    }
}

TEST_CASE("site_look: roof readability preserves public buildings outskirts and the far marker") {
    constexpr float ppu = 1000.0f;
    for (const auto kind : {BuildingKind::Church, BuildingKind::StoneWall, BuildingKind::Outskirts}) {
        BuildingSite site;
        site.kind = static_cast<float>(kind);
        for (const float distance : {20.0f, 100.0f, 400.0f, 1000.0f}) {
            const auto original = site_look(site, distance, ppu, true);
            site.rank = static_cast<float>(SettlementRank::Capital);
            const auto urban = site_look(site, distance, ppu, true);
            CHECK(urban.scale == original.scale);
            CHECK(urban.mesh == original.mesh);
            site.rank = static_cast<float>(SettlementRank::Village);
        }
    }
    BuildingSite marker;
    marker.kind = kMarkerKind;
    marker.rank = static_cast<float>(SettlementRank::Town);
    marker.length = 4.0f;
    const auto far = site_look(marker, 1500.0f, ppu);
    CHECK(far.mesh == kMarkerMesh);
    CHECK(far.scale * ppu / 1500.0f ==
          doctest::Approx(kMarkerPixels[static_cast<std::size_t>(SettlementRank::Town)]));
}

TEST_CASE("site_look: city silhouettes hand over to roofs without changing the distant marker") {
    constexpr float ppu = 1000.0f;
    for (const auto rank : {SettlementRank::Town, SettlementRank::Capital}) {
        CAPTURE(static_cast<unsigned>(rank));
        BuildingSite marker;
        marker.kind = kMarkerKind;
        marker.rank = static_cast<float>(rank);
        marker.length = 6.1f;  // A bell tower must not end the marker's handover early.
        const float marker_pixels = kMarkerPixels[static_cast<std::size_t>(rank)];
        CHECK(site_look(marker, 400.0f, ppu).scale == 0.0f);   // The 2-texel reference is 5 px.
        const auto handover = site_look(marker, 500.0f, ppu);  // 4 px: one third remains.
        CHECK(handover.mesh == kMarkerMesh);
        CHECK(handover.scale * ppu / 500.0f == doctest::Approx(marker_pixels / 3.0f));
        const auto far = site_look(marker, 1500.0f, ppu);
        CHECK(far.mesh == kMarkerMesh);
        CHECK(far.scale * ppu / 1500.0f == doctest::Approx(marker_pixels));
        marker.length = 2.0f;
        CHECK(site_look(marker, 500.0f, ppu).scale == doctest::Approx(handover.scale));
        marker.length = 1.0f;  // A genuinely short skyline retains its original reference height.
        CHECK(site_look(marker, 500.0f, ppu).scale * ppu / 500.0f == doctest::Approx(marker_pixels));
        marker.length = 6.1f;
        const auto overview = site_look(marker, 10000.0f, ppu);
        if (rank == SettlementRank::Town) {
            CHECK(overview.scale == 0.0f);
        } else {
            CHECK(overview.mesh == kMarkerMesh);
            CHECK(overview.scale * ppu / 10000.0f == doctest::Approx(marker_pixels));
        }
    }
    // Sloboda and ostrog markers still hand over according to their tallest building.
    for (const auto rank : {SettlementRank::Sloboda, SettlementRank::Ostrog}) {
        BuildingSite marker;
        marker.kind = kMarkerKind;
        marker.rank = static_cast<float>(rank);
        marker.length = 4.0f;
        CHECK(site_look(marker, 500.0f, ppu).scale == 0.0f);
        const auto far = site_look(marker, 1500.0f, ppu);
        CHECK(far.mesh == kMarkerMesh);
        // Sloboda is already thinning at 2/3 px per texel (cutoff .6, full at .9).
        const float far_fraction = rank == SettlementRank::Sloboda ? 2.0f / 9.0f : 1.0f;
        CHECK(far.scale * ppu / 1500.0f ==
              doctest::Approx(kMarkerPixels[static_cast<std::size_t>(rank)] * far_fraction));
        CHECK(site_look(marker, 10000.0f, ppu).scale == 0.0f);
    }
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

namespace {

bool same_city_meshes(const SettlementMeshes& a, const SettlementMeshes& b) {
    if (a.vertices.size() != b.vertices.size() || a.indices != b.indices) {
        return false;
    }
    for (std::size_t mesh = 0; mesh < kSettlementMeshCount; ++mesh) {
        if (a.meshes[mesh].first_index != b.meshes[mesh].first_index ||
            a.meshes[mesh].index_count != b.meshes[mesh].index_count ||
            a.meshes[mesh].base_vertex != b.meshes[mesh].base_vertex) {
            return false;
        }
    }
    // ModelVertex consists of eight floats, no padding; compare every bit, including normals/materials.
    return std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(ModelVertex)) == 0;
}

void check_city_budget(const SettlementMeshes& atlas) {
    CHECK(atlas.vertices.size() <= kCitySilhouetteMaxVertices);
    CHECK(atlas.indices.size() / 3 <= kCitySilhouetteMaxTriangles);
    for (std::size_t mesh = 0; mesh < kSettlementMeshCount; ++mesh) {
        const ModelMeshRange& range = atlas.meshes[mesh];
        CAPTURE(mesh);
        REQUIRE(range.index_count > 0);
        REQUIRE(range.index_count % 3 == 0);
        REQUIRE(range.first_index + range.index_count <= atlas.indices.size());
        const std::size_t begin = static_cast<std::size_t>(range.base_vertex);
        const std::size_t end = mesh + 1 == kSettlementMeshCount
                                    ? atlas.vertices.size()
                                    : static_cast<std::size_t>(atlas.meshes[mesh + 1].base_vertex);
        for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
            REQUIRE(begin + atlas.indices[i] < end);
        }
        for (std::size_t i = begin; i < end; ++i) {
            const ModelVertex& v = atlas.vertices[i];
            CHECK(std::isfinite(v.x));
            CHECK(std::isfinite(v.y));
            CHECK(std::isfinite(v.z));
            CHECK(std::hypot(v.nx, v.ny, v.nz) == doctest::Approx(1.0f).epsilon(1e-4));
            CHECK(v.part >= 0.0f);
            CHECK(v.part < static_cast<float>(BuildingMaterial::Count));
            CHECK(v.shade >= 0.0f);
            CHECK(v.shade <= 1.0f);
            CHECK(v.z >= -0.61f);
            CHECK(v.z <= (mesh == kMarkerMesh ? 1.0f : kBuildingHeights[mesh / kBuildingLodCount]) + 1e-3f);
        }
    }
    for (std::size_t kind = 0; kind < kBuildingKindCount; ++kind) {
        CHECK(atlas.meshes[kind * 2 + 1].index_count < atlas.meshes[kind * 2].index_count);
    }
}

}  // namespace

TEST_CASE("settlement atlas: imported windmill, timber tower and open tent belfry retain both LODs") {
    const auto atlas = build_settlement_meshes();
    check_city_budget(atlas);
    const auto triangles = [&](BuildingKind kind, std::size_t lod) {
        return atlas.meshes[static_cast<std::size_t>(kind) * kBuildingLodCount + lod].index_count / 3U;
    };
    CHECK(triangles(BuildingKind::Windmill, 0) == 56U);
    CHECK(triangles(BuildingKind::Windmill, 1) == 20U);
    CHECK(triangles(BuildingKind::WoodTower, 0) == 24U);
    CHECK(triangles(BuildingKind::WoodTower, 1) == 12U);
    CHECK(triangles(BuildingKind::BellTower, 0) == 168U);
    CHECK(triangles(BuildingKind::BellTower, 1) == 24U);

    const auto has_part = [](const SettlementMeshes& meshes, std::size_t lod, BuildingMaterial part) {
        const auto& range =
            meshes.meshes[static_cast<std::size_t>(BuildingKind::BellTower) * kBuildingLodCount + lod];
        for (std::uint32_t i = 0; i < range.index_count; ++i) {
            const auto idx =
                static_cast<std::size_t>(range.base_vertex) + meshes.indices[range.first_index + i];
            if (meshes.vertices[idx].part == static_cast<float>(part)) {
                return true;
            }
        }
        return false;
    };
    for (std::size_t lod = 0; lod < kBuildingLodCount; ++lod) {
        CHECK(has_part(atlas, lod, BuildingMaterial::GreenRoof));
        CHECK(has_part(atlas, lod, BuildingMaterial::Brick));
    }
    CitySilhouetteDesc desc;
    CHECK_FALSE(has_part(build_city_silhouette(desc), 0, BuildingMaterial::GreenRoof));
    desc.style = CitySilhouetteStyle::TentRoof;
    CHECK(has_part(build_city_silhouette(desc), 0, BuildingMaterial::GreenRoof));
}

TEST_CASE("city silhouette: six rank/style variants are deterministic and fit the A11 atlas budget") {
    std::vector<SettlementMeshes> variants;
    const SettlementMeshes legacy = build_settlement_meshes();
    for (const SettlementRank rank : {SettlementRank::Capital, SettlementRank::Town}) {
        for (const CitySilhouetteStyle style :
             {CitySilhouetteStyle::Masonry, CitySilhouetteStyle::TentRoof, CitySilhouetteStyle::Timber}) {
            CitySilhouetteDesc desc;
            desc.rank = rank;
            desc.style = style;
            desc.seed = 1703;
            desc.wall_merlons = 8;  // Upper topology bound, not just defaults.
            desc.dome_sides = 12;
            desc.tower_height = 0.8f;
            desc.church_width = 0.9f;
            const SettlementMeshes atlas = build_city_silhouette(desc);
            check_city_budget(atlas);
            CHECK(same_city_meshes(atlas, build_city_silhouette(desc)));
            for (const SettlementMeshes& previous : variants) {
                CHECK_FALSE(same_city_meshes(atlas, previous));
            }
            // Marker geometry and its materials stay untouched at both distance extremes.
            const auto marker_vertices = [](const SettlementMeshes& meshes) {
                return meshes.vertices.size() -
                       static_cast<std::size_t>(meshes.meshes[kMarkerMesh].base_vertex);
            };
            REQUIRE(marker_vertices(atlas) == marker_vertices(legacy));
            CHECK(std::memcmp(atlas.vertices.data() + atlas.meshes[kMarkerMesh].base_vertex,
                              legacy.vertices.data() + legacy.meshes[kMarkerMesh].base_vertex,
                              marker_vertices(atlas) * sizeof(ModelVertex)) == 0);
            desc.seed += 1;
            CHECK_FALSE(same_city_meshes(atlas, build_city_silhouette(desc)));
            variants.push_back(atlas);
        }
    }
    CHECK(same_city_meshes(legacy, build_settlement_meshes()));
}

TEST_CASE("city silhouette: invalid size/topology inputs are bounded before generation") {
    CitySilhouetteDesc desc;
    desc.rank = SettlementRank::Village;  // Single central dome, no corner drums.
    desc.wall_merlons = std::numeric_limits<std::uint32_t>::max();
    desc.dome_sides = std::numeric_limits<std::uint32_t>::max();
    desc.tower_height = std::numeric_limits<float>::quiet_NaN();
    desc.church_width = std::numeric_limits<float>::infinity();
    const SettlementMeshes high = build_city_silhouette(desc);
    desc.wall_merlons = 8;
    desc.dome_sides = 12;
    desc.tower_height = 1.0f;
    desc.church_width = 1.0f;
    CHECK(same_city_meshes(high, build_city_silhouette(desc)));
    check_city_budget(high);
    desc.wall_merlons = 0;
    desc.dome_sides = 0;
    desc.tower_height = -1.0f;
    desc.church_width = 0.0f;
    const SettlementMeshes low = build_city_silhouette(desc);
    desc.wall_merlons = 1;
    desc.dome_sides = 6;
    desc.tower_height = 0.65f;
    desc.church_width = 0.65f;
    CHECK(same_city_meshes(low, build_city_silhouette(desc)));
    check_city_budget(low);
    const std::size_t cathedral = static_cast<std::size_t>(BuildingKind::Cathedral) * kBuildingLodCount;
    desc.rank = SettlementRank::Town;
    const auto town = build_city_silhouette(desc);
    desc.rank = SettlementRank::Capital;
    const auto capital = build_city_silhouette(desc);
    CHECK(low.meshes[cathedral].index_count < town.meshes[cathedral].index_count);
    CHECK(town.meshes[cathedral].index_count < capital.meshes[cathedral].index_count);
}

TEST_CASE("city landmarks: shipped plans bind to historical seats and Peter's fort uses its own date") {
    namespace content = pat::content;
    namespace mapdata = pat::mapdata;
    const pat::data::DirectorySource source(PATRIARCH_DATA_DIR);
    const auto definitions = content::load_city_landmarks(source);
    REQUIRE(definitions.has_value());
    REQUIRE(definitions.value().size() == 10);
    const auto seats = content::read_seat_points(std::filesystem::path(PATRIARCH_DATA_DIR) / "history" /
                                                 "1703" / "seats.geojson");
    REQUIRE(seats.has_value());
    const auto fort =
        std::ranges::find(definitions.value(), "petropavlovsk_fort_1703", &content::LandmarkDefinition::key);
    REQUIRE(fort != definitions.value().end());
    REQUIRE(fort->location.has_value());
    CHECK(fort->visible_from == pat::sim::Date::from_ymd(1703, 5, 16).days());
    CHECK(fort->plan.parts.empty());
    REQUIRE(fort->plan.enclosures.size() == 1);
    CHECK(fort->plan.enclosures.front().wall == mapdata::LandmarkKind::Palisade);

    mapdata::MapData map;
    map.width = 256;
    map.height = 128;
    map.heights.assign(map.pixel_count(), 100);
    map.provinces.assign(map.pixel_count(), 1);
    map.materials.assign(map.pixel_count(), static_cast<std::uint8_t>(mapdata::Material::Plains));
    std::vector<std::string> keys;
    std::vector<mapdata::SettlementSite> sites;
    for (const auto& definition : definitions.value()) {
        if (definition.location) {
            continue;
        }
        CHECK(std::ranges::find(seats.value(), definition.key, &content::SeatPoint::key) !=
              seats.value().end());
        keys.push_back(definition.key);
        const auto id = static_cast<std::uint16_t>(keys.size());
        const auto rank = definition.key == "ru-moskva" ? SettlementRank::Capital : SettlementRank::Town;
        sites.push_back({24.0f * id, 40.0f, id, rank, id});
        map.provinces[map.index(24U * id, 40)] = id;
    }
    content::SettlementInputs inputs;
    inputs.keys = keys;
    CHECK(content::bind_city_landmarks(definitions.value(), map, inputs, sites).empty());
    inputs.seats = seats.value();
    auto landmarks = content::bind_city_landmarks(definitions.value(), map, inputs, sites);
    REQUIRE(landmarks.size() == 9);  // the fort requires map georeferencing
    const auto index_of = [&](std::string_view key) {
        return static_cast<std::size_t>(std::ranges::find(keys, key) - keys.begin());
    };
    const SettlementSite unnamed{230.0f, 100.0f, 10, SettlementRank::Ostrog, 42};
    sites.push_back(unnamed);
    const auto& moscow = sites[index_of("ru-moskva")];
    const auto& kazan = sites[index_of("ru-kazan")];
    const auto& smolensk = sites[index_of("ru-smolensk")];
    const auto& arkhangelsk = sites[index_of("ru-arkhangelsk")];
    const auto before_fort = layout_settlements(sites, map, {}, landmarks);
    const auto unnamed_layout = layout_settlements(std::span(&unnamed, 1), map, {});
    REQUIRE_FALSE(unnamed_layout.sites.empty());
    REQUIRE(before_fort.sites.size() >= unnamed_layout.sites.size());
    const auto unnamed_sites = std::span(before_fort.sites).last(unnamed_layout.sites.size());
    CHECK(std::memcmp(unnamed_sites.data(), unnamed_layout.sites.data(), unnamed_sites.size_bytes()) == 0);
    const auto near = [&](const mapdata::SettlementSite& site, BuildingKind kind, bool limewashed) {
        return std::ranges::count_if(before_fort.sites, [&](const BuildingSite& building) {
            return std::hypot(building.x - site.x, building.y - site.y) < 6.0f &&
                   building.kind == static_cast<float>(kind) && (building.seed < 0.0f) == limewashed;
        });
    };
    CHECK(near(moscow, BuildingKind::BellTower, false) == 1);
    const auto moscow_at = [&](BuildingKind kind, float dx, float dy) {
        return std::ranges::count_if(before_fort.sites, [&](const BuildingSite& building) {
            return building.kind == static_cast<float>(kind) &&
                   std::hypot(building.x - (moscow.x + dx), building.y - (moscow.y + dy)) < 0.001f;
        });
    };
    CHECK(moscow_at(BuildingKind::StoneTower, 1.9f, -2.35f) == 1);
    CHECK(moscow_at(BuildingKind::StoneTower, 1.6f, 1.8f) == 1);
    CHECK(moscow_at(BuildingKind::StoneWall, 1.75f, -0.275f) == 1);
    const auto moscow_outside = [&](BuildingKind kind, float min_radius) {
        return std::ranges::any_of(before_fort.sites, [&](const BuildingSite& building) {
            return building.rank == static_cast<float>(SettlementRank::Capital) &&
                   building.kind == static_cast<float>(kind) &&
                   std::hypot(building.x - moscow.x, building.y - moscow.y) >= min_radius;
        });
    };
    CHECK((moscow_outside(BuildingKind::Izba, 4.0f) || moscow_outside(BuildingKind::RaisedIzba, 4.0f)));
    CHECK(moscow_outside(BuildingKind::Church, 4.9f));
    CHECK(moscow_outside(BuildingKind::Palisade, 12.0f));
    CHECK(moscow_outside(BuildingKind::Windmill, 14.4f));
    CHECK(near(kazan, BuildingKind::StoneWall, true) > 10);
    CHECK(near(smolensk, BuildingKind::StoneTower, false) == 10);
    CHECK(near(arkhangelsk, BuildingKind::Cathedral, false) == 0);

    mapdata::GeoRef georef;
    georef.projection = mapdata::Projection::equirectangular;
    georef.datum = mapdata::Datum::wgs84;
    georef.lon_central_udeg = 30'316'400;
    georef.lat_origin_udeg = 59'950'200;
    georef.lat_std1_udeg = 60'000'000;
    georef.origin_x_mm = -80'000'000;
    georef.origin_y_mm = 85'000'000;
    georef.pixel_size_x_mm = georef.pixel_size_y_mm = 1'000'000;
    const auto projection = mapdata::GeoProjection::create(georef);
    REQUIRE(projection.has_value());
    inputs.projection = &projection.value();
    landmarks = content::bind_city_landmarks(definitions.value(), map, inputs, sites);
    REQUIRE(landmarks.size() == 10);
    const auto standalone = std::ranges::find_if(landmarks, &mapdata::CityLandmark::standalone);
    REQUIRE(standalone != landmarks.end());
    CHECK(standalone->site.x == doctest::Approx(80.5f).epsilon(0.02));
    CHECK(standalone->site.y == doctest::Approx(85.5f).epsilon(0.02));
    CHECK(standalone->site.province == 0);
    const auto layout = layout_settlements(sites, map, {}, landmarks);
    REQUIRE(layout.dated_ranges.size() == 1);
    CHECK(layout.permanent_sites == before_fort.sites.size());
    CHECK(layout.clearings.size() == before_fort.clearings.size());
    CHECK(visible_settlement_sites(layout.permanent_sites, layout.dated_ranges, fort->visible_from - 1) ==
          layout.permanent_sites);
    CHECK(visible_settlement_sites(layout.permanent_sites, layout.dated_ranges, fort->visible_from) ==
          layout.sites.size());
    CHECK(count_kind(layout, BuildingKind::Palisade) > count_kind(before_fort, BuildingKind::Palisade));
    const auto fort_sites = std::span(layout.sites).subspan(layout.permanent_sites);
    CHECK(std::ranges::all_of(fort_sites, [](const BuildingSite& building) {
        return building.kind == static_cast<float>(BuildingKind::Palisade) || building.kind == kMarkerKind;
    }));
}

TEST_CASE("city landmarks: complete ensembles fit the shore or riverbank") {
    namespace mapdata = pat::mapdata;
    mapdata::MapData map;
    map.width = map.height = 64;
    map.heights.assign(map.pixel_count(), 100);
    map.provinces.assign(map.pixel_count(), 1);
    map.materials.assign(map.pixel_count(), static_cast<std::uint8_t>(mapdata::Material::Plains));

    mapdata::CityLandmark landmark;
    landmark.site = {32.5f, 32.5f, 0, SettlementRank::Ostrog, 42};
    landmark.standalone = true;
    landmark.visible_from = 1;
    landmark.plan.parts.push_back({.kind = mapdata::LandmarkKind::Cathedral, .offset = {}});
    mapdata::LandmarkEnclosure enclosure;
    enclosure.wall = mapdata::LandmarkKind::Palisade;
    enclosure.corners = {{-3.0f, -1.0f}, {3.0f, -1.0f}, {3.0f, 1.0f}, {-3.0f, 1.0f}};
    landmark.plan.enclosures.push_back(enclosure);
    const auto landmarks = std::span(&landmark, 1);
    const auto dry = layout_settlements({}, map, {}, landmarks);
    const auto wall_count = count_kind(dry, BuildingKind::Palisade);
    REQUIRE(wall_count > 0);
    REQUIRE(count_kind(dry, BuildingKind::Cathedral) == 1);

    const auto wall_span_x = [](const BuildingSite& building) {
        return building.kind == static_cast<float>(BuildingKind::Palisade)
                   ? 0.5f * building.size * building.length * std::abs(std::cos(building.turn))
                   : 0.0f;
    };
    const auto set_land = [&](auto on_land) {
        for (std::uint32_t y = 0; y < map.height; ++y) {
            for (std::uint32_t x = 0; x < map.width; ++x) {
                map.heights[map.index(x, y)] = on_land(x) ? 100 : 0;
            }
        }
    };

    SUBCASE("a dated standalone fort moves away from the coast with its clearing") {
        set_land([](std::uint32_t x) { return x >= 32; });
        const auto coast = layout_settlements({}, map, {}, landmarks);
        REQUIRE(coast.sites.size() == dry.sites.size());
        CHECK(coast.per_kind == dry.per_kind);
        REQUIRE(coast.dated_ranges.size() == 1);
        CHECK(coast.clearings.empty());
        const auto& marker = coast.sites.back();
        REQUIRE(marker.kind == kMarkerKind);
        CHECK(marker.x > landmark.site.x);
        const auto& clearing = coast.dated_ranges.front().clearing;
        CHECK(clearing.x == marker.x);
        CHECK(clearing.y == marker.y);
        for (const auto& building : coast.sites) {
            CHECK(building.x - wall_span_x(building) >= 32.0f);
            CHECK(std::hypot(building.x - clearing.x, building.y - clearing.y) + wall_span_x(building) <
                  clearing.radius);
        }
    }

    SUBCASE("a seat centre moves its walls and buildings together past a river ribbon") {
        landmark.standalone = false;
        landmark.site.province = 1;
        std::vector<RiverVertex> rivers;
        for (std::uint32_t y = 0; y < map.height; ++y) {
            RiverVertex river;
            river.x = landmark.site.x;
            river.y = static_cast<float>(y) + 0.5f;
            river.half_width = 1.0f;
            rivers.push_back(river);
            for (std::uint32_t x = 33; x < map.width; ++x) {
                map.provinces[map.index(x, y)] = 2;
            }
        }
        const auto wet = layout_settlements(std::span(&landmark.site, 1), map, rivers, landmarks);
        REQUIRE(count_kind(wet, BuildingKind::Palisade) == wall_count);
        REQUIRE(count_kind(wet, BuildingKind::Cathedral) == 1);
        const auto marker = std::ranges::find(wet.sites, kMarkerKind, &BuildingSite::kind);
        REQUIRE(marker != wet.sites.end());
        CHECK(marker->x < landmark.site.x);
        for (const auto& building : wet.sites) {
            if (building.kind == static_cast<float>(BuildingKind::Palisade) ||
                building.kind == static_cast<float>(BuildingKind::Cathedral)) {
                CHECK(landmark.site.x - building.x - wall_span_x(building) > rivers.front().half_width);
            }
        }
    }

    SUBCASE("an unsuitable shoreline leaves no partial fort or dated clearing") {
        set_land([](std::uint32_t x) { return x == 32; });
        const auto blocked = layout_settlements({}, map, {}, landmarks);
        CHECK(blocked.sites.empty());
        CHECK(blocked.dated_ranges.empty());
        CHECK(blocked.clearings.empty());
    }
}

TEST_CASE("outskirts: seeded plots follow contours, farmland masks and river exclusions") {
    pat::mapdata::MapData map;
    map.width = 128;
    map.height = 128;
    map.heights.resize(map.pixel_count());
    map.provinces.assign(map.pixel_count(), 1);
    map.materials.assign(map.pixel_count(), static_cast<std::uint8_t>(pat::mapdata::Material::Plains));
    for (std::uint32_t y = 0; y < map.height; ++y) {
        for (std::uint32_t x = 0; x < map.width; ++x) {
            map.heights[map.index(x, y)] = static_cast<std::uint16_t>(100 + x * 10);
        }
    }
    const SettlementSite site{64.5f, 64.5f, 1, SettlementRank::Sloboda, 1703};
    const auto lay = [&](const SettlementSite& s) {
        return layout_settlements(std::span<const SettlementSite>(&s, 1), map, {});
    };
    const SettlementLayout first = lay(site);
    REQUIRE(count_kind(first, BuildingKind::Outskirts) == 3);
    const SettlementLayout again = lay(site);
    REQUIRE(first.sites.size() == again.sites.size());
    CHECK(std::memcmp(first.sites.data(), again.sites.data(), first.sites.size() * sizeof(BuildingSite)) ==
          0);
    for (const BuildingSite& s : first.sites) {
        if (s.kind == static_cast<float>(BuildingKind::Outskirts)) {
            CHECK(std::abs(std::cos(s.turn)) < 1e-5f);  // Along contours of the eastward slope.
            CHECK(std::hypot(s.x - site.x, s.y - site.y) == doctest::Approx(7.5f));
            CHECK(site_look(s, 100.0f, 100.0f).scale > 0.0f);  // Medium footprint: one pixel per texel.
            CHECK(site_look(s, 1000.0f, 100.0f).scale == 0.0f);
        }
    }
    for (auto& density : map.vegetation.density) {
        density.assign(map.pixel_count(), 0);
    }
    const SettlementLayout masked = lay(site);
    CHECK(count_kind(masked, BuildingKind::Outskirts) == 0);
    std::vector<BuildingSite> original_sites;
    for (const BuildingSite& s : first.sites) {
        if (s.kind != static_cast<float>(BuildingKind::Outskirts)) {
            original_sites.push_back(s);
        }
    }
    REQUIRE(original_sites.size() == masked.sites.size());
    CHECK(std::memcmp(
              original_sites.data(), masked.sites.data(), original_sites.size() * sizeof(BuildingSite)) == 0);
    const auto centre_circle = [&](const SettlementClearing& c) { return c.x == site.x && c.y == site.y; };
    const auto decorated_circle = std::find_if(first.clearings.begin(), first.clearings.end(), centre_circle);
    const auto original_circle =
        std::find_if(masked.clearings.begin(), masked.clearings.end(), centre_circle);
    REQUIRE(decorated_circle != first.clearings.end());
    REQUIRE(original_circle != masked.clearings.end());
    CHECK(decorated_circle->radius == original_circle->radius);
    CHECK(first.clearings.size() == masked.clearings.size() + 3);
    map.vegetation.density[static_cast<std::size_t>(pat::mapdata::Vegetation::Farmland)].assign(
        map.pixel_count(), 255);
    CHECK(count_kind(lay(site), BuildingKind::Outskirts) == 3);
    std::vector<RiverVertex> rivers;
    for (const BuildingSite& s : first.sites) {
        if (s.kind == static_cast<float>(BuildingKind::Outskirts)) {
            RiverVertex v;
            v.x = s.x;
            v.y = s.y;
            v.half_width = 1.0f;
            rivers.push_back(v);
        }
    }
    CHECK(count_kind(layout_settlements(std::span<const SettlementSite>(&site, 1), map, rivers),
                     BuildingKind::Outskirts) == 0);
    for (const SettlementRank rank :
         {SettlementRank::Village, SettlementRank::Town, SettlementRank::Ostrog, SettlementRank::Capital}) {
        SettlementSite ranked = site;
        ranked.rank = rank;
        CHECK(count_kind(lay(ranked), BuildingKind::Outskirts) == 3);
    }
}
