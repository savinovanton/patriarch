#include "pat/mapdata/geo_projection.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace pat::mapdata;

namespace {

/// GEOR of the stage-1 candidate projections (docs/dev/geodata-pipeline.md section 5).
GeoRef georef(std::string_view kind) {
    GeoRef g;
    g.datum = Datum::wgs84;
    g.lon_central_udeg = 100'000'000;
    g.pixel_size_x_mm = 1'300'000;
    g.pixel_size_y_mm = 1'300'000;
    g.origin_x_mm = -5'324'800'000;
    g.origin_y_mm = 3'342'400'000;
    g.bbox_min_lon_udeg = 15'000'000;
    g.bbox_max_lon_udeg = -165'000'000;
    g.bbox_min_lat_udeg = 28'000'000;
    g.bbox_max_lat_udeg = 82'000'000;
    if (kind == "albers" || kind == "lcc") {
        g.projection = kind == "albers" ? Projection::albers : Projection::lambert_conformal;
        g.lat_origin_udeg = 58'000'000;
        g.lat_std1_udeg = 47'000'000;
        g.lat_std2_udeg = 69'000'000;
    } else if (kind == "laea") {
        g.projection = Projection::lambert_azimuthal;
        g.lat_origin_udeg = 62'000'000;
    } else if (kind == "eqc") {
        g.projection = Projection::equirectangular;
        g.lat_std1_udeg = 50'000'000;
    } else {  // "lcc1": one standard parallel, false easting/northing
        g.projection = Projection::lambert_conformal;
        g.lat_origin_udeg = 58'000'000;
        g.lat_std1_udeg = 58'000'000;
        g.lat_std2_udeg = 58'000'000;
        g.false_easting_mm = 500'000'000;
        g.false_northing_mm = -200'000'000;
    }
    return g;
}

struct Reference {
    const char* projection;
    const char* place;
    double lon, lat, x, y;
};

// PROJ 9.9.0 (pyproj 3.8.0, conda-forge), EPSG:4326 -> the PROJ string of each candidate.
constexpr Reference kReference[] = {
    {"albers", "moscow", 37.6173, 55.7558, -3346896.120, 1375820.342},
    {"albers", "dezhnev", -169.65, 66.08, 2979192.562, 3210691.496},
    {"albers", "rudolf", 58.0, 81.8, -822274.292, 2820921.382},
    {"albers", "vladivostok", 131.9, 43.1, 2532976.881, -1070783.822},
    {"albers", "kaliningrad", 20.5, 54.7, -3998318.739, 2232163.457},
    {"lcc", "moscow", 37.6173, 55.7558, -3318194.351, 1417841.842},
    {"lcc", "dezhnev", -169.65, 66.08, 2934099.343, 3224960.017},
    {"lcc", "rudolf", 58.0, 81.8, -699389.011, 2928119.855},
    {"lcc", "vladivostok", 131.9, 43.1, 2535528.914, -1031721.431},
    {"lcc", "kaliningrad", 20.5, 54.7, -3943051.860, 2291383.420},
    {"laea", "moscow", 37.6173, 55.7558, -3312578.731, 1046575.268},
    {"laea", "dezhnev", -169.65, 66.08, 2730302.059, 2900290.141},
    {"laea", "rudolf", 58.0, 81.8, -622944.541, 2418572.661},
    {"laea", "vladivostok", 131.9, 43.1, 2532044.186, -1484490.963},
    {"laea", "kaliningrad", 20.5, 54.7, -3861885.630, 1969359.399},
    {"eqc", "moscow", 37.6173, 55.7558, -4472574.689, 6181373.881},
    {"eqc", "dezhnev", -169.65, 66.08, 6477711.339, 7331759.822},
    {"eqc", "rudolf", 58.0, 81.8, -3011221.652, 9086138.047},
    {"eqc", "vladivostok", 131.9, 43.1, 2287094.540, 4773829.255},
    {"eqc", "kaliningrad", 20.5, 54.7, -5699812.412, 6063834.084},
    {"lcc1", "moscow", 37.6173, 55.7558, -2885983.556, 1234659.883},
    {"lcc1", "dezhnev", -169.65, 66.08, 3507561.905, 3079801.767},
    {"lcc1", "rudolf", 58.0, 81.8, -218594.816, 2792075.250},
    {"lcc1", "vladivostok", 131.9, 43.1, 3078728.520, -1254413.736},
    {"lcc1", "kaliningrad", 20.5, 54.7, -3528341.293, 2119929.603},
};

}  // namespace

TEST_CASE("geo projection: forward and inverse match PROJ") {
    for (const Reference& r : kReference) {
        const std::string what = std::string(r.projection) + " " + r.place;
        CAPTURE(what);
        const auto proj = GeoProjection::create(georef(r.projection));
        REQUIRE(proj.has_value());
        const PlanePoint p = proj.value().forward({r.lon, r.lat});
        CHECK(std::abs(p.x_m - r.x) < 0.01);  // centimetres over thousands of kilometres
        CHECK(std::abs(p.y_m - r.y) < 0.01);
        const LonLat back = proj.value().inverse({r.x, r.y});
        CHECK(std::abs(back.lon_deg - r.lon) < 1e-7);  // the reference plane is rounded to 1 mm
        CHECK(std::abs(back.lat_deg - r.lat) < 1e-7);
    }
}

TEST_CASE("geo projection: pixel centres and the antimeridian") {
    const auto proj = GeoProjection::create(georef("lcc"));
    REQUIRE(proj.has_value());
    const PlanePoint c = proj.value().pixel_center(0, 0);
    CHECK(c.x_m == doctest::Approx(-5'324'800.0 + 650.0));
    CHECK(c.y_m == doctest::Approx(3'342'400.0 - 650.0));
    // Chukotka east of 180 E comes back as a western longitude in [-180, 180).
    const PlanePoint d = proj.value().forward({-169.65, 66.08});
    const LonLat back = proj.value().inverse(d);
    CHECK(back.lon_deg == doctest::Approx(-169.65).epsilon(1e-9));
    const LonLat east = proj.value().inverse(proj.value().forward({179.9, 66.0}));
    CHECK(east.lon_deg == doctest::Approx(179.9).epsilon(1e-9));
    // The canvas centre column is the central meridian.
    const LonLat mid = proj.value().pixel_lonlat(4096, 2048);
    CHECK(std::abs(mid.lon_deg - 100.0) < 0.02);  // the pixel centre is 650 m east of it
}

namespace {

/// GEOR of the default north-up projection (tools/geo/stage1.py "eqc": lat_0 0, lat_ts 60, the canvas
/// centre 6 451.3 km north of the equator) and of the Albers variant (centre 680 km north of lat_0).
GeoRef default_georef(bool albers) {
    GeoRef g = georef(albers ? "albers" : "eqc");
    if (!albers) {
        g.lat_origin_udeg = 0;
        g.lat_std1_udeg = 60'000'000;
        g.origin_y_mm = 6'451'300'000 + 2'662'400'000;
    }
    return g;
}

struct FactorReference {
    const char* place;
    double lon, lat, x, y;
    double h, k, areal;  // proj_factors: meridional, parallel and areal scale
};

// PROJ 9.9.0 (pyproj 3.8.0): Proj(...)(lon, lat) and Proj.get_factors(lon, lat) for
// "+proj=eqc +lat_0=0 +lon_0=100 +lat_ts=60 +datum=WGS84" (the default since #802) ...
constexpr FactorReference kEqc60[] = {
    {"moscow", 37.6173, 55.7558, -3480954.758, 6181373.881, 1.0, 0.888738615, 0.888738615},
    {"dezhnev", -169.65, 66.08, 5041530.142, 7331759.822, 1.0, 1.232809981, 1.232809981},
    {"rudolf", 58.0, 81.8, -2343600.066, 9086138.047, 1.0, 3.502890651, 3.502890651},
    {"vladivostok", 131.9, 43.1, 1780020.050, 4773829.255, 1.0, 0.685431221, 0.685431221},
    {"kaliningrad", 20.5, 54.7, -4436100.125, 6063834.084, 1.0, 0.865509279, 0.865509279},
    {"anadyr", 177.5, 64.73, 4324500.122, 7181236.662, 1.0, 1.171010144, 1.171010144},
    {"wrangel", -179.5, 71.2, 4491900.127, 7902864.108, 1.0, 1.550751835, 1.550751835},
    {"e179.99", 179.99, 66.0, 4463442.126, 7322839.180, 1.0, 1.228946902, 1.228946902},
    {"w179.99", -179.99, 66.0, 4464558.126, 7322839.180, 1.0, 1.228946902, 1.228946902},
};
// ... and for "+proj=aea +lat_0=58 +lon_0=100 +lat_1=47 +lat_2=69 +datum=WGS84".
constexpr FactorReference kAlbers[] = {
    {"moscow", 37.6173, 55.7558, -3346896.120, 1375820.342, 1.016455072, 0.983811314, 1.0},
    {"dezhnev", -169.65, 66.08, 2979192.562, 3210691.496, 1.010981045, 0.989138229, 1.0},
    {"rudolf", 58.0, 81.8, -822274.292, 2820921.382, 0.764079591, 1.308764180, 1.0},
    {"vladivostok", 131.9, 43.1, 2532976.881, -1070783.822, 0.988928696, 1.011195250, 1.0},
    {"kaliningrad", 20.5, 54.7, -3998318.739, 2232163.457, 1.015219542, 0.985008620, 1.0},
    {"anadyr", 177.5, 64.73, 2919104.305, 2605740.594, 1.014163208, 0.986034587, 1.0},
    {"wrangel", -179.5, 71.2, 2310430.722, 3016919.047, 0.986743526, 1.013434569, 1.0},
    {"e179.99", 179.99, 66.0, 2835900.215, 2769210.397, 1.011198831, 0.988925194, 1.0},
    {"w179.99", -179.99, 66.0, 2836256.819, 2770034.597, 1.011198831, 0.988925194, 1.0},
};

void check_against_proj(bool albers, std::span<const FactorReference> references) {
    const auto made = GeoProjection::create(default_georef(albers));
    REQUIRE(made.has_value());
    const GeoProjection& proj = made.value();
    for (const FactorReference& r : references) {
        CAPTURE(r.place);
        const PlanePoint p = proj.forward({r.lon, r.lat});
        CHECK(std::abs(p.x_m - r.x) < 0.01);
        CHECK(std::abs(p.y_m - r.y) < 0.01);
        const LonLat back = proj.inverse({r.x, r.y});
        CHECK(std::abs(back.lon_deg - r.lon) < 1e-7);
        CHECK(std::abs(back.lat_deg - r.lat) < 1e-7);
        const ScaleFactors f = proj.scale_factors({r.lon, r.lat});
        CHECK(std::abs(f.meridian - r.h) < 1e-7);
        CHECK(std::abs(f.parallel - r.k) < 1e-7);
        CHECK(std::abs(f.areal - r.areal) < 1e-7);
        // Raster round trip: the cursor position of the point gives the point back, inside the canvas.
        const RasterPoint px = proj.lonlat_raster({r.lon, r.lat});
        CHECK(px.x >= 0.0);
        CHECK(px.x < 8192.0);
        CHECK(px.y >= 0.0);
        CHECK(px.y < 4096.0);
        const LonLat cursor = proj.raster_lonlat(px);
        CHECK(std::abs(cursor.lon_deg - r.lon) < 1e-9);
        CHECK(std::abs(cursor.lat_deg - r.lat) < 1e-9);
    }
}

}  // namespace

TEST_CASE("geo projection: default eqc and Albers match PROJ, scale factors included") {
    SUBCASE("eqc lat_ts 60") {
        check_against_proj(false, kEqc60);
    }
    SUBCASE("albers") {
        check_against_proj(true, kAlbers);
    }
}

TEST_CASE("geo projection: raster coordinates, the antimeridian and Chukotka") {
    const auto made = GeoProjection::create(default_georef(false));
    REQUIRE(made.has_value());
    const GeoProjection& proj = made.value();
    // Pixel (x, y) covers [x, x + 1): its centre is the raster point (x + 0.5, y + 0.5).
    const PlanePoint corner = proj.raster_to_plane({0.0, 0.0});
    CHECK(corner.x_m == doctest::Approx(-5'324'800.0));
    CHECK(corner.y_m == doctest::Approx(6'451'300.0 + 2'662'400.0));
    const RasterPoint centre = proj.plane_to_raster(proj.pixel_center(17, 23));
    CHECK(centre.x == doctest::Approx(17.5));
    CHECK(centre.y == doctest::Approx(23.5));
    const LonLat c = proj.pixel_lonlat(17, 23);
    const LonLat r = proj.raster_lonlat({17.5, 23.5});
    CHECK(c.lon_deg == r.lon_deg);
    CHECK(c.lat_deg == r.lat_deg);

    // The canvas is continuous across 180 degrees: 179.99 E and 179.99 W are neighbours (1.1 km at
    // 66 N, less than a pixel) from west to east, and Chukotka lies inside the canvas to the right.
    const RasterPoint e = proj.lonlat_raster({179.99, 66.0});
    const RasterPoint w = proj.lonlat_raster({-179.99, 66.0});
    CHECK(w.x > e.x);
    CHECK(w.x - e.x < 1.0);
    CHECK(w.y == doctest::Approx(e.y));
    const RasterPoint dezhnev = proj.lonlat_raster({-169.65, 66.08});
    CHECK(dezhnev.x > w.x);
    CHECK(dezhnev.x < 8192.0);
    // Exactly on the antimeridian the longitude comes back normalised to the [-180, 180) range.
    const LonLat on = proj.raster_lonlat(proj.lonlat_raster({180.0, 66.0}));
    CHECK(std::abs(std::abs(on.lon_deg) - 180.0) < 1e-9);
    // North-up: the column of a meridian is the same at every latitude.
    CHECK(proj.lonlat_raster({150.0, 45.0}).x == doctest::Approx(proj.lonlat_raster({150.0, 75.0}).x));
}

TEST_CASE("geo projection: province statistics measure area and distance distortion") {
    // A 4x2 corner of the default canvas: three provinces, one of them over two rows.
    const auto made = GeoProjection::create(default_georef(false));
    REQUIRE(made.has_value());
    const GeoProjection& proj = made.value();
    const std::vector<std::uint16_t> ids{1, 1, 2, 0, 1, 3, 3, 0};
    const std::vector<ProvinceGeoStats> stats = province_geo_stats(proj, 4, 2, ids, 4);
    REQUIRE(stats.size() == 5);
    CHECK(stats[0].pixels == 0);
    CHECK(stats[4].pixels == 0);  // in the table but without pixels
    CHECK(stats[4].area_km2 == 0.0);
    CHECK(stats[1].pixels == 3);
    CHECK(stats[1].map_area_km2 == doctest::Approx(3 * 1.69));
    CHECK(stats[1].area_km2 ==
          doctest::Approx((2 * proj.pixel_area_m2(0, 0) + proj.pixel_area_m2(0, 1)) * 1e-6));
    // Centroid of pixels (0,0), (1,0), (0,1): raster (1/3 + 0.5, 1/3 + 0.5).
    const LonLat centroid = proj.raster_lonlat({1.0 / 3.0 + 0.5, 1.0 / 3.0 + 0.5});
    CHECK(stats[1].centroid.lon_deg == doctest::Approx(centroid.lon_deg));
    CHECK(stats[1].centroid.lat_deg == doctest::Approx(centroid.lat_deg));
    // The top left corner is near 82 N: eqc keeps meridians true and stretches parallels ~3.6x.
    CHECK(stats[1].scale.meridian == doctest::Approx(1.0).epsilon(1e-6));
    CHECK(stats[1].scale.parallel > 3.0);
    CHECK(stats[1].area_scale() == doctest::Approx(stats[1].scale.areal).epsilon(1e-4));
    // province_areas_km2 is the area column of the same statistics.
    const std::vector<double> km2 = province_areas_km2(proj, 4, 2, ids, 4);
    REQUIRE(km2.size() == 5);
    for (std::size_t id = 0; id < km2.size(); ++id) {
        CHECK(km2[id] == stats[id].area_km2);
    }
}

TEST_CASE("geo projection: degenerate parameters are rejected") {
    CHECK_FALSE(GeoProjection::create(GeoRef{}).has_value());
    GeoRef g = georef("lcc");
    g.lat_std1_udeg = 40'000'000;
    g.lat_std2_udeg = -40'000'000;  // the cone opens to neither pole
    CHECK_FALSE(GeoProjection::create(g).has_value());
    g = georef("albers");
    g.lat_std1_udeg = 30'000'000;
    g.lat_std2_udeg = -30'000'000;
    CHECK_FALSE(GeoProjection::create(g).has_value());
    g = georef("laea");
    g.lat_origin_udeg = 90'000'000;
    CHECK_FALSE(GeoProjection::create(g).has_value());
}

// ---- Real areas (#802: the north-up projection is not equal-area, gameplay uses km^2) ------------

TEST_CASE("geo projection: pixel areas are real square metres on the ellipsoid") {
    // Albers is equal-area: every pixel is 1.3 km x 1.3 km = 1.69 km^2, wherever it lies.
    auto albers = GeoProjection::create(georef("albers"));
    REQUIRE(albers.has_value());
    for (const auto& [x, y] : {std::pair{100U, 100U}, std::pair{4096U, 2048U}, std::pair{8000U, 4000U}}) {
        CHECK(albers.value().pixel_area_m2(x, y) == doctest::Approx(1.69e6).epsilon(1e-6));
    }
    CHECK_FALSE(albers.value().area_depends_on_row_only());

    // Equirectangular: a pixel is a lon/lat rectangle, so its area depends on the row only.
    GeoRef g = georef("eqc");
    auto eqc = GeoProjection::create(g);
    REQUIRE(eqc.has_value());
    const GeoProjection& p = eqc.value();
    CHECK(p.area_depends_on_row_only());
    // The area of a row shrinks with the cosine of its latitude (up to the ellipsoid's small correction).
    const double lat_top = p.pixel_lonlat(0, 0).lat_deg;
    const double lat_bottom = p.pixel_lonlat(0, 4095).lat_deg;
    REQUIRE(lat_top > lat_bottom + 10.0);
    const double ratio = p.pixel_area_m2(0, 0) / p.pixel_area_m2(0, 4095);
    const double cosines =
        std::cos(lat_top * std::numbers::pi / 180.0) / std::cos(lat_bottom * std::numbers::pi / 180.0);
    CHECK(ratio == doctest::Approx(cosines).epsilon(0.01));
    CHECK(p.pixel_area_m2(0, 100) == doctest::Approx(p.pixel_area_m2(7000, 100)).epsilon(1e-9));

    // province_areas_km2 sums the pixels of each province.
    const std::uint32_t w = 4;
    const std::uint32_t h = 2;
    const std::vector<std::uint16_t> ids{1, 1, 2, 0, 1, 2, 2, 0};
    const std::vector<double> km2 = province_areas_km2(albers.value(), w, h, ids, 2);
    REQUIRE(km2.size() == 3);
    CHECK(km2[0] == 0.0);
    CHECK(km2[1] == doctest::Approx(3 * 1.69).epsilon(1e-6));
    CHECK(km2[2] == doctest::Approx(3 * 1.69).epsilon(1e-6));
}
