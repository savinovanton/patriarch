// mapgen import (Geo-3): stage-1 geodata -> PMD2 set, on small synthetic inputs.

#include "pat/core/json_reader.hpp"
#include "pat/mapdata/map_import.hpp"
#include "pat/mapdata/map_migrate.hpp"
#include "pat/mapdata/nature_layer.hpp"
#include "pat/mapdata/physical_fixes.hpp"
#include "pat/mapdata/pmd2_container.hpp"
#include "pat/mapdata/provenance_json.hpp"
#include "pat/mapdata/province_layer.hpp"
#include "pat/mapdata/rivers.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "test_files.hpp"

using namespace pat::mapdata;

namespace {

constexpr std::uint32_t kW = 64;
constexpr std::uint32_t kH = 32;

template <class T>
int code_of(const pat::core::Result<T, pat::core::Error>& r) {
    return r.has_value() ? 0 : r.error().code;
}

GeoRef test_georef() {
    GeoRef g;
    g.projection = Projection::lambert_conformal;
    g.datum = Datum::wgs84;
    g.lat_origin_udeg = 58'000'000;
    g.lon_central_udeg = 100'000'000;
    g.lat_std1_udeg = 47'000'000;
    g.lat_std2_udeg = 69'000'000;
    g.origin_x_mm = -3'200'000'000;  // 64 x 32 pixels of 100 km around the central meridian
    g.origin_y_mm = 2'000'000'000;
    g.pixel_size_x_mm = 100'000'000;
    g.pixel_size_y_mm = 100'000'000;
    g.bbox_min_lon_udeg = 15'000'000;
    g.bbox_max_lon_udeg = -165'000'000;  // across the antimeridian
    g.bbox_min_lat_udeg = 28'000'000;
    g.bbox_max_lat_udeg = 82'000'000;
    g.proj_text = "+proj=lcc +lat_0=58 +lon_0=100 +lat_1=47 +lat_2=69";
    return g;
}

std::size_t at(std::uint32_t x, std::uint32_t y) {
    return static_cast<std::size_t>(y) * kW + x;
}

/// Sea in the west (columns 0..7) with a 2x2 island, a sea pocket inside the land, a lake, a block
/// of land without DEM data, one pixel below sea level and one too high to represent.
Stage1Data synthetic() {
    Stage1Data d;
    d.width = kW;
    d.height = kH;
    d.projection_id = "lcc";
    d.georef = test_georef();
    d.provenance.manifest_version = 1;
    d.provenance.sources.push_back({"copernicus-dem-glo90", "", {{"tile.tif", {}}}});
    d.provenance.steps.push_back({"reproject:lcc-v1", 0x1234});
    d.height_m.assign(static_cast<std::size_t>(kW) * kH, 0);
    d.water.assign(static_cast<std::size_t>(kW) * kH, 0);
    for (std::uint32_t y = 0; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            const std::size_t i = at(x, y);
            if (x < 8) {
                d.water[i] = 1;
                d.height_m[i] = kStage1NoData;
            } else {
                d.height_m[i] = static_cast<std::int16_t>(100 + 10 * x + 3 * y);
            }
        }
    }
    for (std::uint32_t y = 5; y <= 6; ++y) {  // island in the sea
        for (std::uint32_t x = 3; x <= 4; ++x) {
            d.water[at(x, y)] = 0;
            d.height_m[at(x, y)] = 12;
        }
    }
    for (std::uint32_t y = 10; y <= 12; ++y) {  // lake
        for (std::uint32_t x = 30; x <= 33; ++x) {
            d.water[at(x, y)] = 2;
            d.height_m[at(x, y)] = 50;
        }
    }
    for (std::uint32_t y = 25; y <= 26; ++y) {  // sea pocket (a second sea body)
        for (std::uint32_t x = 50; x <= 51; ++x) {
            d.water[at(x, y)] = 1;
        }
    }
    for (std::uint32_t y = 3; y <= 6; ++y) {  // land without DEM data
        for (std::uint32_t x = 40; x <= 44; ++x) {
            d.height_m[at(x, y)] = kStage1NoData;
        }
    }
    d.height_m[at(20, 20)] = -30;  // land below sea level (a Caspian-like depression)
    d.height_m[at(60, 2)] = 9500;  // above the representable range
    return d;
}

ImportParams params(unsigned threads) {
    ImportParams p;
    p.province_count = 4;
    p.seed = 7;
    p.threads = threads;
    return p;
}

std::string descriptor(const std::string& height_path = "height.i16", const char* sha = "null") {
    return std::string(R"({
  "format": "patriarch-geo-stage1", "format_version": 1,
  "projection_id": "lcc", "width": 64, "height": 32,
  "area": {"west_udeg": 15000000, "south_udeg": 28000000, "east_udeg": 195000000, "north_udeg": 82000000},
  "georef": {"version": 1, "projection": 2, "datum": 1, "lat_origin_udeg": 58000000,
             "lon_central_udeg": 100000000, "lat_std1_udeg": 47000000, "lat_std2_udeg": 69000000,
             "false_easting_mm": 0, "false_northing_mm": 0, "origin_x_mm": -3200000000,
             "origin_y_mm": 2000000000, "pixel_size_x_mm": 100000000, "pixel_size_y_mm": 100000000,
             "bbox_min_lon_udeg": 15000000, "bbox_max_lon_udeg": -165000000,
             "bbox_min_lat_udeg": 28000000, "bbox_max_lat_udeg": 82000000, "epsg": 0,
             "proj_text": "+proj=lcc +lat_0=58 +lon_0=100 +lat_1=47 +lat_2=69"},
  "provenance": {"manifest_version": 1,
    "sources": [{"id": "copernicus-dem-glo90", "version": null, "files": [{"path": "tile.tif", "sha256": )") +
           sha + R"(}]}],
    "steps": [{"id": "reproject:lcc-v1", "params_hash": "0x0000000000001234"}],
    "tools": {"gdal": "3.13.3", "proj": "9.9.0"}},
  "files": {"height": {"path": ")" +
           height_path + R"(", "type": "int16le"}, "water": {"path": "water.u8", "type": "uint8"}}
})";
}

void write_rasters(const std::filesystem::path& dir, const Stage1Data& d) {
    std::ofstream h(dir / "height.i16", std::ios::binary);
    for (const std::int16_t v : d.height_m) {
        const auto u = static_cast<std::uint16_t>(v);
        h.put(static_cast<char>(u & 0xFFU));
        h.put(static_cast<char>(u >> 8U));
    }
    std::ofstream w(dir / "water.u8", std::ios::binary);
    w.write(reinterpret_cast<const char*>(d.water.data()), static_cast<std::streamsize>(d.water.size()));
}

}  // namespace

TEST_CASE("import: a synthetic stage-1 input gives a valid PMD2 pair") {
    const Stage1Data in = synthetic();
    const auto built = import_stage1(in, params(1));
    REQUIRE_MESSAGE(built.has_value(), (built.has_value() ? "" : built.error().message));
    const PhysicalLayer& l = built.value().layers.physical;
    const ProvinceLayer& p = built.value().layers.provinces;
    const ImportReport& r = built.value().report;
    CHECK(validate_physical(l).has_value());
    CHECK(validate_provinces(l, p).has_value());
    CHECK(l.georef == in.georef);
    CHECK(l.sea_level == kImportSeaLevel);
    CHECK(l.metres_per_unit_milli == kImportMetresPerUnitMilli);

    // Water: bodies in raster order, seas at sea level, the lake flat at its lowest shore.
    REQUIRE(l.water_bodies.size() == 3);
    CHECK(l.water_bodies[0].key == "sea");
    CHECK(l.water_bodies[1].key == "lake");
    CHECK(l.water_bodies[1].kind == WaterKind::lake);
    CHECK(l.water_bodies[2].key == "sea-2");
    CHECK(r.seas == 2);
    CHECK(r.lakes == 1);
    // Shore heights are 100 + 10x + 3y metres; the lowest is at (29, 10): 100 + 290 + 30 = 420 m.
    const std::uint16_t lake_surface = l.water_bodies[1].surface_level;
    CHECK(lake_surface == kImportSeaLevel + 2800);  // 420 m / 0.15
    for (std::uint32_t y = 10; y <= 12; ++y) {
        for (std::uint32_t x = 30; x <= 33; ++x) {
            CHECK(l.heights[at(x, y)] == lake_surface);
            CHECK(l.materials[at(x, y)] == static_cast<std::uint8_t>(Material::ShallowWater));
        }
    }
    CHECK(l.heights[at(7, 20)] < kImportSeaLevel);       // sea bed next to the coast
    CHECK(l.heights[at(0, 20)] < l.heights[at(7, 20)]);  // deeper away from it

    // Land: DEM kept (rounded to 0.15 m units), below-sea land stays land, the top is clamped, holes filled.
    CHECK(l.heights[at(10, 0)] == kImportSeaLevel + 1333);  // 200 m
    CHECK(l.water_body[at(20, 20)] == 0);
    CHECK(l.heights[at(20, 20)] == kImportSeaLevel - 200);  // -30 m
    CHECK(l.heights[at(60, 2)] == 65535);
    CHECK(r.clamped_px == 1);
    CHECK(r.nodata_filled_px == 20);
    CHECK(l.heights[at(42, 4)] > kImportSeaLevel);
    for (std::size_t i = 0; i < l.pixel_count(); ++i) {
        const auto m = static_cast<Material>(l.materials[i]);
        const bool water_material = m == Material::DeepWater || m == Material::ShallowWater;
        CHECK(water_material == (l.water_body[i] != 0));
    }

    // Provinces: every land pixel is covered, the island is a province of its own.
    CHECK(r.land_px == p.pixel_count() - 8U * kH + 4U - 12U - 4U);
    CHECK(p.entries.size() == r.placeholder_provinces + r.island_provinces);
    const std::uint16_t island = p.province_id[at(3, 5)];
    REQUIRE(island != 0);
    CHECK(p.entries[island - 1U].area_px == 4);
    CHECK(p.entries[island - 1U].coastal);
    CHECK(p.entries[island - 1U].neighbors.empty());
    CHECK(p.entries[0].key == "p0001");
    REQUIRE(l.provenance.has_value());
    CHECK(l.provenance->builder == "mapgen import");
    CHECK(l.provenance->steps.back().step_id == "import:stage2-v1");
    REQUIRE(p.provenance.has_value());
    CHECK(p.provenance->steps.back().step_id == "provinces:placeholder-v1");
}

TEST_CASE("import: the result does not depend on the number of threads") {
    const Stage1Data in = synthetic();
    const auto a = import_stage1(in, params(1));
    const auto b = import_stage1(in, params(4));
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    CHECK(a.value().layers.physical == b.value().layers.physical);
    CHECK(a.value().layers.provinces == b.value().layers.provinces);
}

TEST_CASE("import: the written set loads back through load_map") {
    const auto built = import_stage1(synthetic(), params(2));
    REQUIRE(built.has_value());
    pat::test::TempDir dir("map_import");
    REQUIRE(write_map_set(dir.path(), built.value().layers).has_value());
    const auto expected = build_map_data(built.value().layers.physical, built.value().layers.provinces);
    REQUIRE(expected.has_value());
    for (const char* name : {kPhysicalFileName, kProvincesFileName}) {
        CAPTURE(name);
        const auto back = load_map(dir.path() / name);
        REQUIRE_MESSAGE(back.has_value(), (back.has_value() ? "" : back.error().message));
        CHECK(back.value() == expected.value());
    }
}

TEST_CASE("import: the map carries the water mask for land below sea level and lakes above it") {
    Stage1Data in = synthetic();
    for (std::uint32_t y = 20; y <= 21; ++y) {  // a depression below sea level (the Caspian lowland)
        for (std::uint32_t x = 20; x <= 21; ++x) {
            in.height_m[at(x, y)] = -20;
        }
    }
    const auto built = import_stage1(in, params(1));
    REQUIRE(built.has_value());
    const auto map = build_map_data(built.value().layers.physical, built.value().layers.provinces);
    REQUIRE(map.has_value());
    const MapData& m = map.value();
    REQUIRE(m.has_water_mask());

    const std::size_t low = at(20, 20);
    CHECK(m.heights[low] < m.sea_level);
    CHECK(m.is_land(low));
    CHECK(m.provinces[low] != 0);
    CHECK(m.surface_height(low) == m.heights[low]);

    const std::size_t lake = at(31, 11);
    CHECK_FALSE(m.is_land(lake));
    const WaterSurface& surface = m.water_surfaces[static_cast<std::size_t>(m.water_body[lake]) - 1];
    CHECK(surface.own_level);
    CHECK(surface.level > m.sea_level);
    CHECK(m.surface_height(lake) == surface.level);

    const std::size_t sea = at(1, 1);
    CHECK_FALSE(m.is_land(sea));
    CHECK(m.water_surfaces[static_cast<std::size_t>(m.water_body[sea]) - 1] ==
          WaterSurface{false, m.sea_level});
    CHECK(m.surface_height(sea) == m.heights[sea]);
}

TEST_CASE("import: invalid inputs are errors") {
    {
        Stage1Data d = synthetic();
        d.water[at(20, 20)] = 3;
        CHECK(code_of(import_stage1(d, params(1))) == import_error::kBadWaterCode);
    }
    {
        Stage1Data d = synthetic();
        d.water.assign(d.water.size(), 1);
        CHECK(code_of(import_stage1(d, params(1))) == import_error::kNoLand);
    }
    {
        Stage1Data d = synthetic();
        d.height_m.pop_back();
        CHECK(code_of(import_stage1(d, params(1))) == import_error::kRasterSize);
    }
    {
        Stage1Data d = synthetic();
        d.georef.bbox_max_lon_udeg = d.georef.bbox_min_lon_udeg;
        CHECK(code_of(import_stage1(d, params(1))) == physical_error::kBadGeoref);
    }
}

TEST_CASE("import: the stage-1 descriptor") {
    const auto d = parse_stage1_descriptor(descriptor());
    REQUIRE_MESSAGE(d.has_value(), (d.has_value() ? "" : d.error().message));
    CHECK(d.value().width == kW);
    CHECK(d.value().height == kH);
    CHECK(d.value().projection_id == "lcc");
    CHECK(d.value().georef == test_georef());
    CHECK(d.value().unverified_files == 1);
    CHECK(d.value().height_file == "height.i16");
    REQUIRE(d.value().provenance.steps.size() == 1);
    CHECK(d.value().provenance.steps[0].params_hash == 0x1234U);
    REQUIRE(d.value().provenance.sources.size() == 1);
    CHECK(d.value().provenance.sources[0].source_version.empty());

    const auto hashed = parse_stage1_descriptor(
        descriptor("height.i16", "\"00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF\""));
    REQUIRE(hashed.has_value());
    CHECK(hashed.value().unverified_files == 0);
    CHECK(hashed.value().provenance.sources[0].files[0].sha256[1] == 0x11);
    CHECK(hashed.value().provenance.sources[0].files[0].sha256[31] == 0xFF);

    CHECK(code_of(parse_stage1_descriptor("{}")) == import_error::kBadDescriptor);
    CHECK(code_of(parse_stage1_descriptor("not json")) == import_error::kBadDescriptor);
    CHECK(code_of(parse_stage1_descriptor(descriptor("../height.i16"))) == import_error::kBadDescriptor);
    CHECK(code_of(parse_stage1_descriptor(descriptor("height.i16", "\"abc\""))) ==
          import_error::kBadDescriptor);
    std::string v2 = descriptor();
    v2.replace(v2.find("\"format_version\": 1"), 19, "\"format_version\": 2");
    CHECK(code_of(parse_stage1_descriptor(v2)) == import_error::kBadDescriptor);
    std::string big = descriptor();
    big.replace(big.find("\"datum\": 1"), 10, "\"datum\": 300");
    CHECK(code_of(parse_stage1_descriptor(big)) == import_error::kBadDescriptor);
}

namespace {

/// The descriptor with files.vegetation of the given type.
std::string descriptor_with_vegetation(const char* type = "uint8x4") {
    std::string d = descriptor();
    const std::string water = R"("water": {"path": "water.u8", "type": "uint8"})";
    d.replace(d.find(water),
              water.size(),
              water + R"(, "vegetation": {"path": "vegetation.u8", "type": ")" + type + "\"}");
    return d;
}

/// Land-cover planes for synthetic(): conifer 120 in the west half of the land, farmland 100 and bog
/// 200 in the east half (300 > 255, so stage 2 scales it down).
std::vector<std::uint8_t> synthetic_vegetation() {
    const std::size_t n = static_cast<std::size_t>(kW) * kH;
    std::vector<std::uint8_t> planes(n * kVegetationCount, 0);
    for (std::uint32_t y = 0; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            const std::size_t i = at(x, y);
            if (x < 36) {
                planes[i] = 120;  // conifer (on the sea too: water must clear it)
            } else {
                planes[2 * n + i] = 100;  // farmland
                planes[3 * n + i] = 200;  // bog
            }
        }
    }
    return planes;
}

}  // namespace

TEST_CASE("import: stage-1 vegetation becomes the vegetation layer, pooled on land") {
    Stage1Data in = synthetic();
    const auto without = import_stage1(in, params(1));
    REQUIRE(without.has_value());
    CHECK(without.value().layers.vegetation.empty());
    CHECK_FALSE(without.value().report.vegetation);

    in.vegetation = synthetic_vegetation();
    const auto built = import_stage1(in, params(1));
    REQUIRE_MESSAGE(built.has_value(), (built.has_value() ? "" : built.error().message));
    const VegetationLayer& v = built.value().layers.vegetation;
    CHECK(built.value().report.vegetation);
    REQUIRE(validate_vegetation(v, kW, kH).has_value());
    CHECK(v.shift == 1);
    const std::uint32_t cw = kW / 2;
    const auto cell = [&](Vegetation t, std::uint32_t x, std::uint32_t y) {
        return v.density[static_cast<std::size_t>(t)][static_cast<std::size_t>(y / 2) * cw + x / 2];
    };
    CHECK(cell(Vegetation::Conifer, 0, 0) == 0);      // open sea
    CHECK(cell(Vegetation::Conifer, 20, 0) == 120);   // land in the west
    CHECK(cell(Vegetation::Conifer, 30, 12) == 60);   // the top half of the cell is the lake
    CHECK(cell(Vegetation::Farmland, 40, 20) == 85);  // 100 * 255 / 300
    CHECK(cell(Vegetation::Bog, 40, 20) == 170);      // 200 * 255 / 300
    auto threaded = params(3);
    CHECK(import_stage1(in, threaded).value().layers.vegetation == v);

    // The written set loads back with the densities.
    pat::test::TempDir dir("map_import_vegetation");
    REQUIRE(write_map_set(dir.path(), built.value().layers).has_value());
    const auto back = load_map(dir.path() / kPhysicalFileName);
    REQUIRE_MESSAGE(back.has_value(), (back.has_value() ? "" : back.error().message));
    CHECK(back.value().vegetation == v);

    in.vegetation.pop_back();
    CHECK(code_of(import_stage1(in, params(1))) == import_error::kRasterSize);
}

TEST_CASE("import: files.vegetation of the descriptor and read_stage1") {
    const auto d = parse_stage1_descriptor(descriptor_with_vegetation());
    REQUIRE_MESSAGE(d.has_value(), (d.has_value() ? "" : d.error().message));
    CHECK(d.value().vegetation_file == "vegetation.u8");
    CHECK(parse_stage1_descriptor(descriptor()).value().vegetation_file.empty());
    CHECK(code_of(parse_stage1_descriptor(descriptor_with_vegetation("uint8"))) ==
          import_error::kBadDescriptor);

    const Stage1Data in = synthetic();
    const std::vector<std::uint8_t> planes = synthetic_vegetation();
    pat::test::TempDir dir("stage1_vegetation");
    dir.write("stage1.json", descriptor_with_vegetation());
    write_rasters(dir.path(), in);
    {
        std::ofstream v(dir.path() / "vegetation.u8", std::ios::binary);
        v.write(reinterpret_cast<const char*>(planes.data()), static_cast<std::streamsize>(planes.size()));
    }
    const auto read = read_stage1(dir.path());
    REQUIRE_MESSAGE(read.has_value(), (read.has_value() ? "" : read.error().message));
    CHECK(read.value().vegetation == planes);
    {
        std::ofstream cut(dir.path() / "vegetation.u8", std::ios::binary);
        cut.write(reinterpret_cast<const char*>(planes.data()),
                  static_cast<std::streamsize>(planes.size() / 2));
    }
    CHECK(code_of(read_stage1(dir.path())) == import_error::kRasterSize);
}

TEST_CASE("import: read_stage1 reads the descriptor and the rasters") {
    const Stage1Data in = synthetic();
    pat::test::TempDir dir("stage1");
    dir.write("stage1.json", descriptor());
    write_rasters(dir.path(), in);
    const auto read = read_stage1(dir.path());
    REQUIRE_MESSAGE(read.has_value(), (read.has_value() ? "" : read.error().message));
    CHECK(read.value().height_m == in.height_m);
    CHECK(read.value().water == in.water);

    {
        std::ofstream cut(dir.path() / "water.u8", std::ios::binary);
        cut.put(0);
    }
    CHECK(code_of(read_stage1(dir.path())) == import_error::kRasterSize);
    pat::test::TempDir empty("stage1_empty");
    CHECK(code_of(read_stage1(empty.path())) == import_error::kIo);
}

// ---- Geo-7: provinces from the zones of 1703 (province_zones.hpp) --------------------------------

namespace {

/// Two zones split at column 36 (a state border), each with two seeds; zone 2 also covers the island
/// in the western sea, which no seed of zone 2 can reach over water. A seed in the sea pocket is snapped.
ZoneSet two_zones() {
    ZoneSet z;
    z.width = kW;
    z.height = kH;
    z.projection_id = "lcc";
    z.raster_file = "zones.u16";
    z.zones = {{1, "russia", 0x30A040}, {2, "sweden", 0x2040C0}};
    z.seeds = {{"ru-a", 1, 12, 8}, {"ru-b", 1, 20, 28}, {"se-a", 2, 50, 10}, {"se-b", 2, 50, 25}};
    z.zone.assign(static_cast<std::size_t>(kW) * kH, 0);
    for (std::uint32_t y = 0; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            z.zone[at(x, y)] = x < 36 ? 1 : 2;
        }
    }
    for (std::uint32_t y = 5; y <= 6; ++y) {
        for (std::uint32_t x = 3; x <= 4; ++x) {
            z.zone[at(x, y)] = 2;  // the island belongs to the second zone
        }
    }
    return z;
}

std::vector<std::uint8_t> land_of(const Stage1Data& d) {
    std::vector<std::uint8_t> land(d.water.size());
    for (std::size_t i = 0; i < land.size(); ++i) {
        land[i] = d.water[i] == 0 ? 1 : 0;
    }
    return land;
}

std::string zones_json() {
    return R"({"format": "patriarch-geo-zones", "format_version": 1, "width": 64, "height": 32,
  "projection_id": "lcc", "raster": {"path": "zones.u16", "type": "uint16le", "sha256": null},
  "zones": [{"id": 1, "key": "russia", "color_rgb": 3186752}, {"id": 2, "key": "sweden", "color_rgb": 2113728}],
  "seeds": [{"key": "ru-a", "zone": 1, "x": 12, "y": 8}, {"key": "ru-b", "zone": 1, "x": 20, "y": 28},
            {"key": "se-a", "zone": 2, "x": 50, "y": 10}, {"key": "se-b", "zone": 2, "x": 50, "y": 25}]})";
}

}  // namespace

TEST_CASE("zones: provinces grow from seeds and never cross a zone border") {
    const Stage1Data d = synthetic();
    const ZoneSet z = two_zones();
    const auto got = zone_provinces(z, land_of(d));
    REQUIRE_MESSAGE(got.has_value(), (got.has_value() ? "" : got.error().message));
    const ZoneProvinces& p = got.value();
    CHECK(p.seeded == 4);
    CHECK(p.snapped == 1);  // se-b stands in the sea pocket and is moved onto the land next to it
    // The island of zone 2 cannot be reached over water: it gets its own province.
    CHECK(p.leftover == 1);
    REQUIRE(p.keys.size() == 5);
    CHECK(p.keys[4] == "sweden-1");
    CHECK(p.province_id[at(3, 5)] == 5);
    for (std::size_t i = 0; i < p.province_id.size(); ++i) {
        const std::uint16_t id = p.province_id[i];
        if (d.water[i] != 0) {
            CHECK(id == 0);
            continue;
        }
        REQUIRE(id != 0);
        const bool east = i % kW >= 36;
        if (id == 1 || id == 2) {
            CHECK_FALSE(east);
        } else {
            CHECK((east || id == 5));
        }
    }
    // Same input, same output.
    const auto again = zone_provinces(z, land_of(d));
    REQUIRE(again.has_value());
    CHECK(again.value().province_id == p.province_id);
    CHECK(again.value().colors == p.colors);
}

TEST_CASE("zones: snapped seeds skip positions held by original and relocated seeds") {
    const Stage1Data d = synthetic();
    ZoneSet z = two_zones();
    // Two seeds in the sea pocket both prefer reserved neighbours. The later dry seed keeps
    // its original position, and the snapped seeds take distinct free positions in order.
    z.seeds = {{"se-a", 2, 50, 25}, {"se-b", 2, 51, 25}, {"se-dry", 2, 49, 24}};
    const auto got = zone_provinces(z, land_of(d));
    REQUIRE_MESSAGE(got.has_value(), (got.has_value() ? "" : got.error().message));
    const auto& p = got.value();
    REQUIRE(p.keys.size() >= 3);
    CHECK(p.seeded == 3);
    CHECK(p.snapped == 2);
    CHECK(p.keys[0] == "se-a");
    CHECK(p.keys[1] == "se-b");
    CHECK(p.keys[2] == "se-dry");
    CHECK(p.province_id[at(50, 24)] == 1);
    CHECK(p.province_id[at(51, 24)] == 2);
    CHECK(p.province_id[at(49, 24)] == 3);
}

TEST_CASE("zones: the import uses the zones instead of the placeholder split") {
    const Stage1Data d = synthetic();
    const ZoneSet z = two_zones();
    ImportParams ip = params(2);
    ip.zones = &z;
    const auto built = import_stage1(d, ip);
    REQUIRE_MESSAGE(built.has_value(), (built.has_value() ? "" : built.error().message));
    const ProvinceLayer& p = built.value().layers.provinces;
    REQUIRE(p.entries.size() == 5);
    CHECK(p.entries[0].key == "ru-a");
    CHECK(p.entries[4].key == "sweden-1");
    CHECK(built.value().report.zone_seeded_provinces == 4);
    CHECK(built.value().report.zone_leftover_provinces == 1);
    REQUIRE(p.provenance.has_value());
    CHECK(p.provenance->steps.at(0).step_id == "provinces:zones-v2");
    ip.threads = 1;
    const auto single = import_stage1(d, ip);
    REQUIRE(single.has_value());
    CHECK(single.value().layers.provinces.province_id == p.province_id);
}

TEST_CASE("zones: bad seeds and descriptors are errors") {
    const Stage1Data d = synthetic();
    ZoneSet far = two_zones();
    far.seeds[3].x = 0;  // zone 2 then starts at column 36: farther than kZoneSeedSnapRadius
    far.seeds[3].y = 0;
    for (std::uint32_t y = 0; y < kH; ++y) {
        for (std::uint32_t x = 0; x < kW; ++x) {
            if (far.zone[at(x, y)] == 2 && x < 36) {
                far.zone[at(x, y)] = 1;  // zone 2 keeps only land east of column 36
            }
        }
    }
    CHECK(code_of(zone_provinces(far, land_of(d))) == import_error::kBadZones);

    ZoneSet twin = two_zones();
    twin.seeds[1].x = 12;
    twin.seeds[1].y = 8;
    CHECK(code_of(zone_provinces(twin, land_of(d))) == import_error::kBadZones);

    ZoneSet clash = two_zones();
    clash.seeds[2].key = "sweden-1";  // repeats the generated key of the island
    CHECK(code_of(zone_provinces(clash, land_of(d))) == import_error::kBadZones);

    ZoneSet small = two_zones();
    small.width = 32;
    ImportParams ip = params(1);
    ip.zones = &small;
    CHECK(code_of(import_stage1(d, ip)) == import_error::kBadZones);

    CHECK(parse_zones_descriptor(zones_json()).has_value());
    std::string text = zones_json();
    text.replace(text.find("\"ru-b\""), 6, "\"ru-a\"");
    CHECK(code_of(parse_zones_descriptor(text)) == import_error::kBadZones);
    text = zones_json();
    text.replace(text.find("\"zone\": 2, \"x\": 50"), 9, "\"zone\": 3");
    CHECK(code_of(parse_zones_descriptor(text)) == import_error::kBadZones);
    text = zones_json();
    text.replace(text.find("\"id\": 2"), 7, "\"id\": 3");
    CHECK(code_of(parse_zones_descriptor(text)) == import_error::kBadZones);
}

namespace {

/// A strip of land 41 x 9 in one zone with seeds "a" at x = 5 and "b" at x = 34 (row 4).
ZoneSet strip() {
    ZoneSet z;
    z.width = 41;
    z.height = 9;
    z.projection_id = "eqc";
    z.zones = {{1, "russia", 0x30A040}};
    z.seeds = {{"a", 1, 5, 4}, {"b", 1, 34, 4}};
    z.zone.assign(static_cast<std::size_t>(z.width) * z.height, 1);
    return z;
}

/// The last column of row 4 that belongs to seed "a" (province 1), scanning from the west.
std::uint32_t last_of_a(const ZoneProvinces& p, std::uint32_t width) {
    std::uint32_t x = 0;
    while (x + 1 < width && p.province_id[4 * width + x + 1] == 1) {
        ++x;
    }
    return x;
}

/// A column-wise raster of the strip: f(x) in every row.
template <class T, class F>
std::vector<T> columns(const ZoneSet& z, F f) {
    std::vector<T> out(static_cast<std::size_t>(z.width) * z.height);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = static_cast<T>(f(static_cast<std::int32_t>(i % z.width)));
    }
    return out;
}

}  // namespace

TEST_CASE("zones: weighted growth puts borders on rivers, watersheds and bogs") {
    ZoneSet z = strip();
    const std::vector<std::uint8_t> land(z.zone.size(), 1);
    const auto grow = [&](const ZoneTerrain& t) {
        auto got = zone_provinces(z, land, t);
        REQUIRE_MESSAGE(got.has_value(), (got.has_value() ? "" : got.error().message));
        return std::move(got).value();
    };
    CHECK(last_of_a(grow({}), z.width) == 19);  // plain growth: the midline

    // A river (class 20) or a bog in column 12: "a" still takes it, "b" stops behind it.
    const std::vector<std::uint8_t> river =
        columns<std::uint8_t>(z, [](std::int32_t x) { return x == 12 ? 20 : 0; });
    z.growth = {100, 0, 0, 100, 0, 0};
    ZoneTerrain t;
    t.rivers = river;
    CHECK(last_of_a(grow(t), z.width) == 12);
    z.growth.river_min_class = 21;  // too small a river to count
    CHECK(last_of_a(grow(t), z.width) == 19);
    const std::vector<std::uint8_t> bog =
        columns<std::uint8_t>(z, [](std::int32_t x) { return x == 12 ? 255 : 0; });
    z.growth = {100, 0, 0, 0, 0, 5000};
    t = {};
    t.bog = bog;
    CHECK(last_of_a(grow(t), z.width) == 12);

    // A ridge 15 m high per pixel around column 12 between two equal valleys: the border climbs onto it.
    const std::vector<std::uint16_t> ridge = columns<std::uint16_t>(
        z, [](std::int32_t x) { return kImportSeaLevel + 100 * std::max(0, 7 - std::abs(x - 12)); });
    z.growth = {100, 100, 0, 0, 0, 0};
    t = {};
    t.heights = ridge;
    CHECK(last_of_a(grow(t), z.width) == 12);
    z.growth.relief_radius = 2;  // the smoothed ridge still pulls the border off the midline
    const std::uint32_t smoothed = last_of_a(grow(t), z.width);
    CHECK(smoothed >= 11);
    CHECK(smoothed <= 14);

    // A tie goes to the smaller key, whatever the order of the seeds: column 20 is 15 steps from both.
    ZoneSet tie = strip();
    tie.seeds = {{"b", 1, 5, 4}, {"a", 1, 35, 4}};
    const auto tied = zone_provinces(tie, land);
    REQUIRE(tied.has_value());
    CHECK(tied.value().province_id[4 * tie.width + 20] == 2);

    t = {};
    const std::vector<std::uint8_t> short_river(5, 0);
    t.rivers = short_river;
    CHECK(code_of(zone_provinces(z, land, t)) == import_error::kBadZones);
}

TEST_CASE("zones: the import weighs the river crossings of its own rivers") {
    const Stage1Data d = synthetic();
    ZoneSet z = two_zones();
    z.growth = {1, 0, 0, 1000, 0, 0};
    PglFile pgl;
    pgl.kind = "river";
    pgl.width = kW;
    pgl.height = kH;
    pgl.lines.push_back({3, "oka", {35 * 16, 18 * 16 + 8, 9 * 16, 18 * 16 + 8}});  // row 18, columns 9..35
    ImportParams ip = params(2);
    ip.zones = &z;
    ip.river_lines = &pgl;
    const auto built = import_stage1(d, ip);
    REQUIRE_MESSAGE(built.has_value(), (built.has_value() ? "" : built.error().message));
    REQUIRE(built.value().rivers.has_value());
    CHECK(built.value().river_report.rivers == 1);
    const std::vector<std::uint8_t>& rivr = built.value().rivers->rank_raster;
    const std::vector<std::uint16_t>& id = built.value().layers.provinces.province_id;
    for (std::uint32_t x = 10; x < 35; ++x) {
        REQUIRE(rivr[at(x, 18)] != 0);
    }
    // Away from the ends of the river (a detour around them is cheap): ru-a north, ru-b south of it.
    // Without the river weight ru-b would reach north of row 18 east of column 20.
    for (std::uint32_t x = 14; x < 32; ++x) {
        CHECK(id[at(x, 17)] == 1);
        CHECK(id[at(x, 19)] == 2);
    }
    ip.threads = 1;
    const auto single = import_stage1(d, ip);
    REQUIRE(single.has_value());
    CHECK(single.value().layers.provinces.province_id == id);
}

TEST_CASE("zones: the growth weights of a version-2 descriptor") {
    std::string text = zones_json();
    const std::string growth =
        R"(, "growth": {"step": 100, "climb_per_m": 40, "relief_radius": 6, "river_per_class": 200, "bog": 7})";
    text.insert(text.rfind('}'), growth);
    CHECK(code_of(parse_zones_descriptor(text)) == import_error::kBadZones);  // growth needs version 2
    text.replace(text.find("\"format_version\": 1"), 19, "\"format_version\": 2");
    const auto parsed = parse_zones_descriptor(text);
    REQUIRE_MESSAGE(parsed.has_value(), (parsed.has_value() ? "" : parsed.error().message));
    const ZoneGrowth want{100, 40, 6, 200, 0, 7};
    CHECK(parsed.value().growth == want);
    ZoneSet plain = parsed.value();
    plain.growth = {};
    CHECK(zones_hash(plain) != zones_hash(parsed.value()));
    for (const auto& [from, to] : std::initializer_list<std::pair<const char*, const char*>>{
             {"\"step\": 100", "\"step\": 0"},
             {"\"relief_radius\": 6", "\"relief_radius\": 33"},
             {"\"bog\": 7", "\"bog\": 10001"},
             {"\"climb_per_m\": 40", "\"climb_per_m\": -1"}}) {
        std::string bad = text;
        bad.replace(bad.find(from), std::string_view(from).size(), to);
        CHECK(code_of(parse_zones_descriptor(bad)) == import_error::kBadZones);
    }
}

TEST_CASE("zones: read_zones reads the descriptor and the raster") {
    const ZoneSet z = two_zones();
    pat::test::TempDir dir("zones");
    dir.write("zones.json", zones_json());
    {
        std::ofstream out(dir.path() / "zones.u16", std::ios::binary);
        for (const std::uint16_t v : z.zone) {
            out.put(static_cast<char>(v & 0xFFU));
            out.put(static_cast<char>(v >> 8U));
        }
    }
    const auto read = read_zones(dir.path() / "zones.json");
    REQUIRE_MESSAGE(read.has_value(), (read.has_value() ? "" : read.error().message));
    CHECK(read.value().zone == z.zone);
    CHECK(read.value().seeds.size() == 4);
    CHECK(zones_hash(read.value()) == zones_hash(z));
    {
        std::ofstream out(dir.path() / "zones.u16", std::ios::binary);
        out.put(9);  // zone 9 is not listed, and the size is wrong
    }
    CHECK(code_of(read_zones(dir.path() / "zones.json")) == import_error::kRasterSize);
}

// ---------------------------------------------------------------------------------------------
// Historical corrections of the physical geography (Geo-6, physical_fixes.hpp)
// ---------------------------------------------------------------------------------------------

namespace {

/// The synthetic lake (columns 30..33, rows 10..12) as drain code 1, plus one land pixel of the code
/// (a reservoir arm missing from the lake mask, Geo-22) and one sea pixel of the code that must stay.
PhysicalFixSet lake_drain(std::int32_t lower_m) {
    PhysicalFixSet s;
    s.width = kW;
    s.height = kH;
    s.projection_id = "lcc";
    s.raster_file = "physical_fixes.u8";
    s.code.assign(static_cast<std::size_t>(kW) * kH, 0);
    for (std::uint32_t y = 10; y <= 12; ++y) {
        for (std::uint32_t x = 30; x <= 33; ++x) {
            s.code[at(x, y)] = 1;
        }
    }
    s.code[at(29, 10)] = 1;
    s.code[at(50, 25)] = 1;
    PhysicalFix f;
    f.id = "lake-reservoir";
    f.kind = PhysicalFixKind::drain;
    f.code = 1;
    f.lower_m = lower_m;
    s.fixes.push_back(f);
    return s;
}

std::string fixes_json() {
    return R"({"format": "patriarch-geo-physical-fixes", "format_version": 2, "width": 64, "height": 32,
  "projection_id": "lcc", "raster": {"path": "physical_fixes.u8", "type": "uint8", "sha256": null},
  "fixes": [{"id": "lake-reservoir", "kind": "drain", "code": 1, "lower_m": 30},
            {"id": "west-sea", "kind": "flood", "level_m": 200, "x": 0, "y": 0},
            {"id": "canals", "kind": "drop_river", "river_keys": ["moscow-canal", "volga-don-canal"]}]})";
}

}  // namespace

TEST_CASE("physical fixes: a drained reservoir becomes land with a valley floor") {
    Stage1Data d = synthetic();
    const PhysicalFixSet s = lake_drain(30);
    const auto applied = apply_physical_fixes(s, d);
    REQUIRE_MESSAGE(applied.has_value(), (applied.has_value() ? "" : applied.error().message));
    CHECK(applied.value().changed_px == std::vector<std::size_t>{13});
    for (std::uint32_t y = 10; y <= 12; ++y) {
        for (std::uint32_t x = 30; x <= 33; ++x) {
            CHECK(d.water[at(x, y)] == 0);
        }
    }
    CHECK(d.height_m[at(30, 10)] == 40);  // next to the former shore: a third of lower_m
    CHECK(d.height_m[at(31, 11)] == 30);  // two pixels in: two thirds
    CHECK(d.water[at(29, 10)] == 0);      // land of the code (an arm of the reservoir) is lowered too
    CHECK(d.height_m[at(29, 10)] == synthetic().height_m[at(29, 10)] - 10);
    CHECK(d.water[at(50, 25)] == 1);  // the sea is never drained
    CHECK(d.height_m[at(50, 25)] == synthetic().height_m[at(50, 25)]);
    REQUIRE(d.provenance.corrections.size() == 1);
    CHECK(d.provenance.corrections[0].correction_id == "lake-reservoir");
    CHECK(d.provenance.corrections[0].content_id == physical_fix_hash(s, s.fixes[0]));
    CHECK(d.provenance.steps.back().step_id == kPhysicalFixesStepId);

    const auto built = import_stage1(d, params(1));
    REQUIRE(built.has_value());
    CHECK(built.value().report.lakes == 0);
    const auto& prov = built.value().layers.physical.provenance;
    REQUIRE(prov.has_value());
    CHECK(prov->corrections == d.provenance.corrections);

    PhysicalFixSet deeper = lake_drain(31);
    CHECK(physical_fix_hash(deeper, deeper.fixes[0]) != physical_fix_hash(s, s.fixes[0]));
}

TEST_CASE("physical fixes: a flood raises the sea over connected low land only") {
    Stage1Data d = synthetic();
    PhysicalFixSet s = lake_drain(0);
    s.fixes.clear();
    PhysicalFix f;
    f.id = "west-sea";
    f.kind = PhysicalFixKind::flood;
    f.level_m = 200;  // column 8 is 180 + 3y m high, column 9 190 + 3y m, the island 12 m
    s.fixes.push_back(f);
    const auto applied = apply_physical_fixes(s, d);
    REQUIRE(applied.has_value());
    CHECK(applied.value().changed_px == std::vector<std::size_t>{7 + 4 + 4});
    CHECK(d.water[at(8, 6)] == 1);
    CHECK(d.water[at(8, 7)] == 0);
    CHECK(d.water[at(9, 3)] == 1);
    CHECK(d.water[at(3, 5)] == 1);    // the island is under water
    CHECK(d.water[at(20, 20)] == 0);  // the low pixel inland is not connected
    CHECK(d.water[at(50, 25)] == 1);  // the sea pocket keeps its code

    Stage1Data dry = synthetic();
    s.fixes[0].x = 20;
    s.fixes[0].y = 20;
    CHECK(code_of(apply_physical_fixes(s, dry)) == import_error::kBadFixes);
    s.fixes[0].x = 0;
    s.projection_id = "albers";
    CHECK(code_of(apply_physical_fixes(s, dry)) == import_error::kBadFixes);
}

TEST_CASE("physical fixes: canals are dropped from the river lines") {
    const auto parsed = parse_physical_fixes(fixes_json());
    REQUIRE_MESSAGE(parsed.has_value(), (parsed.has_value() ? "" : parsed.error().message));
    PglFile pgl;
    pgl.kind = "river";
    pgl.width = kW;
    pgl.height = kH;
    pgl.lines = {{3, "volga", {0, 0, 16, 16}}, {9, "moscow-canal", {0, 0, 16, 0}}, {9, "-", {0, 0, 0, 16}}};
    CHECK(drop_physical_fix_rivers(parsed.value(), pgl) == 1);
    REQUIRE(pgl.lines.size() == 2);
    CHECK(pgl.lines[0].key == "volga");
    CHECK(pgl.lines[1].key == "-");
}

TEST_CASE("physical fixes: the descriptor and read_physical_fixes") {
    const auto ok = parse_physical_fixes(fixes_json());
    REQUIRE(ok.has_value());
    REQUIRE(ok.value().fixes.size() == 3);
    CHECK(ok.value().fixes[0].code == 1);
    CHECK(ok.value().fixes[1].level_m == 200);
    CHECK(ok.value().fixes[2].river_keys.size() == 2);

    const auto bad = [](const std::string& from, const std::string& to) {
        std::string json = fixes_json();
        const auto at_pos = json.find(from);
        REQUIRE(at_pos != std::string::npos);
        json.replace(at_pos, from.size(), to);
        return code_of(parse_physical_fixes(json));
    };
    CHECK(bad("\"id\": \"west-sea\"", "\"id\": \"lake-reservoir\"") == import_error::kBadFixes);
    CHECK(bad("\"kind\": \"flood\"", "\"kind\": \"dam\"") == import_error::kBadFixes);
    CHECK(bad("\"code\": 1", "\"code\": 0") == import_error::kBadFixes);
    CHECK(bad("\"lower_m\": 30", "\"lower_m\": -1") == import_error::kBadFixes);
    CHECK(bad("\"x\": 0", "\"x\": 64") == import_error::kBadFixes);
    CHECK(bad("\"moscow-canal\"", "\"Moscow Canal\"") == import_error::kBadFixes);
    CHECK(bad("\"uint8\"", "\"uint16le\"") == import_error::kBadFixes);
    CHECK(bad("patriarch-geo-physical-fixes", "patriarch-geo-zones") == import_error::kBadFixes);

    const PhysicalFixSet s = lake_drain(30);
    pat::test::TempDir dir("physical_fixes");
    dir.write("physical_fixes.json", fixes_json());
    {
        std::ofstream out(dir.path() / "physical_fixes.u8", std::ios::binary);
        out.write(reinterpret_cast<const char*>(s.code.data()), static_cast<std::streamsize>(s.code.size()));
    }
    const auto read = read_physical_fixes(dir.path() / "physical_fixes.json");
    REQUIRE_MESSAGE(read.has_value(), (read.has_value() ? "" : read.error().message));
    CHECK(read.value().code == s.code);
    CHECK(physical_fix_hash(read.value(), read.value().fixes[0]) == physical_fix_hash(s, s.fixes[0]));
    {
        std::vector<std::uint8_t> unknown = s.code;
        unknown[0] = 7;  // no drain fix has code 7
        std::ofstream out(dir.path() / "physical_fixes.u8", std::ios::binary);
        out.write(reinterpret_cast<const char*>(unknown.data()),
                  static_cast<std::streamsize>(unknown.size()));
    }
    CHECK(code_of(read_physical_fixes(dir.path() / "physical_fixes.json")) == import_error::kBadFixes);
    {
        std::ofstream out(dir.path() / "physical_fixes.u8", std::ios::binary);
        out.put(1);
    }
    CHECK(code_of(read_physical_fixes(dir.path() / "physical_fixes.json")) == import_error::kRasterSize);
}

// ---------------------------------------------------------------------------------------------
// The corrections container of kind 3 and the provenance JSON (Geo-16)
// ---------------------------------------------------------------------------------------------

namespace {

/// lake_drain plus a flood and a canal, with the metadata of format 3 and a provenance.
PhysicalFixSet documented_set() {
    PhysicalFixSet s = lake_drain(30);
    s.raster_file.clear();
    s.date = "1703-01-01";
    s.references = {{"avakyan-1987", "Avakyan A. B. Reservoirs, 1987"}, {"ne-lakes", "Natural Earth lakes"}};
    PhysicalFix& drain = s.fixes[0];
    drain.name = "Lake reservoir";
    drain.year = 1941;
    drain.confidence = FixConfidence::documented;
    drain.sources = {"natural-earth-10m-physical"};
    drain.refs = {"ne-lakes", "avakyan-1987"};
    drain.note = "25 km3 / 4500 km2";
    PhysicalFix flood;
    flood.id = "west-sea";
    flood.kind = PhysicalFixKind::flood;
    flood.level_m = 200;
    flood.name = "West sea";
    flood.confidence = FixConfidence::approximate;
    flood.refs = {"avakyan-1987"};
    flood.note = "level of the time";
    s.fixes.push_back(flood);
    PhysicalFix canal;
    canal.id = "canals";
    canal.kind = PhysicalFixKind::drop_river;
    canal.river_keys = {"moscow-canal", "volga-don-canal"};
    canal.name = "Canals";
    canal.year = 1937;
    canal.confidence = FixConfidence::reconstructed;
    canal.note = "canals of the 20th century";
    s.fixes.push_back(canal);
    Provenance p;
    p.manifest_version = 1;
    p.sources.push_back({"natural-earth-10m-physical", "5.1.1", {{"ne_10m_lakes.zip", {}}}});
    p.steps.push_back({"history:physical-recipe-v1", 0x77});
    s.provenance = p;
    return s;
}

std::vector<std::uint8_t> container_bytes(const PhysicalFixSet& s) {
    auto bytes = serialize_physical_fixes(s);
    REQUIRE_MESSAGE(bytes.has_value(), (bytes.has_value() ? "" : bytes.error().message));
    return std::move(bytes).value();
}

}  // namespace

TEST_CASE("corrections container: a set round-trips through kind 3 with its metadata") {
    const PhysicalFixSet s = documented_set();
    const std::vector<std::uint8_t> bytes = container_bytes(s);
    CHECK(container_bytes(s) == bytes);  // deterministic

    const auto back = read_physical_fixes_container(bytes);
    REQUIRE_MESSAGE(back.has_value(), (back.has_value() ? "" : back.error().message));
    CHECK(back.value() == s);
    CHECK(back.value().fixes[0].refs == std::vector<std::string>{"ne-lakes", "avakyan-1987"});
    CHECK(back.value().code == s.code);

    Pmd2OpenOptions inspect;
    inspect.inspect = true;
    auto reader = Pmd2Reader::open(bytes, inspect);
    REQUIRE(reader.has_value());
    CHECK(reader.value().header().kind == Pmd2Kind::patches);
    CHECK(reader.value().header().bind_key == 0);
    CHECK(reader.value().find(kFixesChunk) != nullptr);
    CHECK(reader.value().find(kFixMaskChunk) != nullptr);

    PhysicalFixSet bare = documented_set();
    bare.provenance.reset();
    const auto bare_back = read_physical_fixes_container(container_bytes(bare));
    REQUIRE(bare_back.has_value());
    CHECK_FALSE(bare_back.value().provenance.has_value());
}

TEST_CASE("corrections container: the container and the JSON give the same map") {
    const PhysicalFixSet s = documented_set();
    const auto back = read_physical_fixes_container(container_bytes(s));
    REQUIRE(back.has_value());
    Stage1Data from_json = synthetic();
    Stage1Data from_container = synthetic();
    PhysicalFixSet plain = s;  // what a format-2 file gives: no metadata, no provenance
    for (PhysicalFix& f : plain.fixes) {
        f.name.clear();
        f.year = 0;
        f.confidence = FixConfidence::unknown;
        f.sources.clear();
        f.refs.clear();
        f.note.clear();
    }
    plain.references.clear();
    plain.provenance.reset();
    REQUIRE(apply_physical_fixes(plain, from_json).has_value());
    REQUIRE(apply_physical_fixes(back.value(), from_container).has_value());
    CHECK(from_json.water == from_container.water);
    CHECK(from_json.height_m == from_container.height_m);
    // PROV: the same corrections (id + hash of parameters and pixels); the container adds its sources
    CHECK(from_json.provenance.corrections == from_container.provenance.corrections);
    REQUIRE(from_container.provenance.sources.size() == from_json.provenance.sources.size() + 1);
    CHECK(from_container.provenance.sources.back().source_id == "natural-earth-10m-physical");
    CHECK(physical_fix_hashes(s) == physical_fix_hashes(plain));  // metadata is not part of the hash
}

TEST_CASE("corrections container: a source already listed gets the missing files only") {
    PhysicalFixSet s = documented_set();
    s.provenance->sources[0].files = {{"a.zip", {}}, {"b.zip", {}}};
    Stage1Data d = synthetic();
    d.provenance.sources.push_back({"natural-earth-10m-physical", "5.1.1", {{"b.zip", {}}}});
    REQUIRE(apply_physical_fixes(s, d).has_value());
    REQUIRE(d.provenance.sources.size() == 2);
    REQUIRE(d.provenance.sources[1].files.size() == 2);
    CHECK(d.provenance.sources[1].files[0].path == "b.zip");
    CHECK(d.provenance.sources[1].files[1].path == "a.zip");
}

TEST_CASE("corrections container: damaged and invalid files are errors") {
    const PhysicalFixSet s = documented_set();
    const std::vector<std::uint8_t> bytes = container_bytes(s);

    std::vector<std::uint8_t> cut(bytes.begin(), bytes.end() - 5);
    CHECK(code_of(read_physical_fixes_container(cut)) == pmd2_error::kFileSize);
    std::vector<std::uint8_t> flipped = bytes;
    flipped[bytes.size() / 2] ^= 0x55U;
    CHECK(code_of(read_physical_fixes_container(flipped)) != 0);

    // a physical container is not a corrections container
    Pmd2Writer writer(Pmd2Kind::physical, 64, 32);
    const std::vector<std::uint8_t> blob{1};
    REQUIRE(writer.add_blob({kFixesChunk, 1, true}, blob).has_value());
    const auto other = writer.finish();
    REQUIRE(other.has_value());
    CHECK(code_of(read_physical_fixes_container(other.value())) == import_error::kBadFixes);

    const auto bad = [&](auto&& change) {
        PhysicalFixSet t = documented_set();
        change(t);
        return code_of(serialize_physical_fixes(t));
    };
    CHECK(bad([](PhysicalFixSet& t) { t.fixes[1].id = "lake-reservoir"; }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.fixes[0].refs.push_back("nobody"); }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.fixes[0].note = "tab\there"; }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.fixes[1].x = 64; }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.code[0] = 9; }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.code.pop_back(); }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.references.push_back(t.references[0]); }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.fixes[2].river_keys.clear(); }) == import_error::kBadFixes);
    CHECK(bad([](PhysicalFixSet& t) { t.provenance->builder = std::string(2000, 'x'); }) ==
          import_error::kBadFixes);
}

TEST_CASE("corrections container: read_physical_fixes takes the container and the JSON alike") {
    const PhysicalFixSet s = documented_set();
    pat::test::TempDir dir("corrections_container");
    {
        const auto bytes = container_bytes(s);
        std::ofstream out(dir.path() / "corrections.pmd", std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const auto read = read_physical_fixes(dir.path() / "corrections.pmd");
    REQUIRE_MESSAGE(read.has_value(), (read.has_value() ? "" : read.error().message));
    CHECK(read.value() == s);
    CHECK(code_of(read_physical_fixes(dir.path() / "missing.pmd")) == import_error::kIo);
}

TEST_CASE("physical fixes: format 3 carries metadata and provenance, format 2 is still read") {
    const auto v2 = parse_physical_fixes(fixes_json());
    REQUIRE(v2.has_value());
    CHECK(v2.value().fixes[0].confidence == FixConfidence::unknown);
    CHECK_FALSE(v2.value().provenance.has_value());

    const std::string v3 =
        R"({"format": "patriarch-geo-physical-fixes", "format_version": 3, "width": 64, "height": 32,
  "projection_id": "lcc", "date": "1703-01-01", "raster": {"path": "physical_fixes.u8", "type": "uint8", "sha256": null},
  "references": [{"key": "atlas", "text": "An atlas"}],
  "provenance": {"manifest_version": 1, "sources": [{"id": "hydrolakes", "version": "1.0",
      "files": [{"path": "h.zip", "sha256": null}]}], "steps": [{"id": "history:physical-recipe-v1", "params_hash": "0x0000000000000077"}]},
  "fixes": [{"id": "lake-reservoir", "kind": "drain", "code": 1, "lower_m": 30, "name": "Lake", "year": 1950,
             "confidence": "reconstructed", "sources": ["hydrolakes"], "refs": ["atlas"], "note": "why"}]})";
    const auto ok = parse_physical_fixes(v3);
    REQUIRE_MESSAGE(ok.has_value(), (ok.has_value() ? "" : ok.error().message));
    CHECK(ok.value().fixes[0].confidence == FixConfidence::reconstructed);
    CHECK(ok.value().fixes[0].sources == std::vector<std::string>{"hydrolakes"});
    REQUIRE(ok.value().provenance.has_value());
    CHECK(ok.value().provenance->sources[0].source_id == "hydrolakes");
    CHECK(ok.value().provenance->steps[0].params_hash == 0x77U);
    CHECK(ok.value().references[0].key == "atlas");

    const auto bad = [&](const std::string& from, const std::string& to) {
        std::string json = v3;
        const auto at_pos = json.find(from);
        REQUIRE(at_pos != std::string::npos);
        json.replace(at_pos, from.size(), to);
        return code_of(parse_physical_fixes(json));
    };
    CHECK(bad("\"reconstructed\"", "\"certain\"") == import_error::kBadFixes);
    CHECK(bad("\"refs\": [\"atlas\"]", "\"refs\": [\"nobody\"]") == import_error::kBadFixes);
    CHECK(bad("\"note\": \"why\"", "\"notes\": \"why\"") == import_error::kBadFixes);
    CHECK(bad("\"format_version\": 3", "\"format_version\": 4") == import_error::kBadFixes);
    CHECK(bad("\"format_version\": 3", "\"format_version\": 1") == import_error::kBadFixes);
    CHECK(bad("\"0x0000000000000077\"", "\"77\"") == import_error::kBadFixes);
}

TEST_CASE("provenance json: sources, corrections and the corrections container") {
    const PhysicalFixSet s = documented_set();
    const std::string fixes_text = physical_fixes_json(s);
    const auto fixes_doc = pat::core::parse_json(fixes_text);
    REQUIRE_MESSAGE(fixes_doc.has_value(), (fixes_doc.has_value() ? "" : fixes_doc.error().message));
    const auto& fixes = fixes_doc.value().find("fixes")->items;
    REQUIRE(fixes.size() == 3);
    CHECK(fixes[0].find("kind")->text == "drain");
    CHECK(fixes[0].find("confidence")->text == "documented");
    CHECK(fixes[0].find("sources")->items[0].text == "natural-earth-10m-physical");
    CHECK(fixes[2].find("kind")->text == "drop_river");
    const auto hashes = physical_fix_hashes(s);
    CHECK(fixes[0].find("content_id")->text.size() == 18);
    CHECK(fixes[1].find("year")->as_i64() == 0);
    CHECK(hashes.size() == 3);

    Provenance p;
    p.builder = "mapgen \"test\"";
    p.manifest_version = 1;
    ProvSource src{"dem", "2023", {{"a/b.tif", {}}, {"c.tif", {}}}};
    src.files[1].sha256[0] = 0xAB;
    p.sources.push_back(src);
    p.corrections.push_back({"rybinsk", 0xFEED});
    const auto doc = pat::core::parse_json(provenance_json(p));
    REQUIRE_MESSAGE(doc.has_value(), (doc.has_value() ? "" : doc.error().message));
    CHECK(doc.value().find("builder")->text == "mapgen \"test\"");
    const auto& files = doc.value().find("sources")->items[0].find("files")->items;
    CHECK(files[0].find("sha256")->is_null());
    CHECK(files[1].find("sha256")->text.substr(0, 4) == "ab00");
    CHECK(doc.value().find("corrections")->items[0].find("content_id")->text == "0x000000000000feed");

    pat::test::TempDir dir("provenance_json");
    const auto bytes = container_bytes(s);
    {
        std::ofstream out(dir.path() / "corrections.pmd", std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    const auto file_json = map_provenance_json(dir.path() / "corrections.pmd");
    REQUIRE_MESSAGE(file_json.has_value(), (file_json.has_value() ? "" : file_json.error().message));
    const auto file_doc = pat::core::parse_json(file_json.value());
    REQUIRE(file_doc.has_value());
    CHECK(file_doc.value().find("format")->text == "patriarch-map-provenance");
    CHECK(file_doc.value().find("kind")->text == "corrections");
    CHECK(file_doc.value().find("provenance")->find("sources")->items[0].find("id")->text ==
          "natural-earth-10m-physical");
    CHECK(file_doc.value().find("corrections")->find("fixes")->items.size() == 3);

    // a physical map built from the corrections: its PROV lists every correction with the same hash
    Stage1Data d = synthetic();
    REQUIRE(apply_physical_fixes(s, d).has_value());
    const auto built = import_stage1(d, params(1));
    REQUIRE(built.has_value());
    REQUIRE(write_map_set(dir.path(), built.value().layers).has_value());
    const auto map_json = map_provenance_json(dir.path() / "physical.pmd");
    REQUIRE_MESSAGE(map_json.has_value(), (map_json.has_value() ? "" : map_json.error().message));
    const auto map_doc = pat::core::parse_json(map_json.value());
    REQUIRE(map_doc.has_value());
    CHECK(map_doc.value().find("kind")->text == "physical");
    CHECK(map_doc.value().find("corrections") == nullptr);
    const auto& corrections = map_doc.value().find("provenance")->find("corrections")->items;
    REQUIRE(corrections.size() == 3);
    CHECK(corrections[0].find("id")->text == "lake-reservoir");
    CHECK(corrections[0].find("content_id")->text == fixes[0].find("content_id")->text);

    CHECK(code_of(map_provenance_json(dir.path() / "nothing.pmd")) == pmd2_error::kIo);
}
