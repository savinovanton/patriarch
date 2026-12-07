// Chimney smoke and mist over water (E5-A12): the CPU side - mist sites, the quad and the look curves.

#include "pat/engine/river_mesh.hpp"
#include "pat/engine/smoke_mist.hpp"
#include "pat/mapdata/map_gen.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace pat::engine;

TEST_CASE("Smoke and mist: look curves") {
    // Smoke: more chimneys in winter; fades out with the distance.
    CHECK(smoke_density(1.0f) > smoke_density(0.0f));
    CHECK(smoke_density(0.0f) > 0.2f);
    CHECK(smoke_density(1.0f) <= 1.0f);
    CHECK(puff_distance_fade(kSmokeFadePixels * 0.5f, kSmokeFadePixels, kSmokeFullPixels) == 0.0f);
    CHECK(puff_distance_fade(kSmokeFullPixels * 2.0f, kSmokeFadePixels, kSmokeFullPixels) == 1.0f);
    const float mid = puff_distance_fade(4.5f, kSmokeFadePixels, kSmokeFullPixels);
    CHECK(mid > 0.0f);
    CHECK(mid < 1.0f);
    // Mist: strongest with the sun low, none at noon in summer, fainter in winter, a little more in autumn.
    CHECK(mist_strength(8.0f, 0.0f, 0.0f) > mist_strength(25.0f, 0.0f, 0.0f));
    CHECK(mist_strength(60.0f, 0.0f, 0.0f) == 0.0f);
    CHECK(mist_strength(8.0f, 1.0f, 0.0f) < mist_strength(8.0f, 0.0f, 0.0f));
    CHECK(mist_strength(8.0f, 0.0f, 1.0f) >= mist_strength(8.0f, 0.0f, 0.0f));
    CHECK(mist_strength(-20.0f, 0.0f, 0.0f) < mist_strength(5.0f, 0.0f, 0.0f));  // faint at night
    CHECK(mist_strength(-20.0f, 0.0f, 0.0f) > 0.0f);
    for (float e = -30.0f; e <= 80.0f; e += 5.0f) {
        const float m = mist_strength(e, 0.3f, 0.5f);
        CHECK(m >= 0.0f);
        CHECK(m <= 1.0f);
    }
}

TEST_CASE("Smoke and mist: the puff quad") {
    const PuffMesh quad = build_puff_mesh();
    CHECK(quad.range.index_count == 6);
    for (const std::uint16_t i : quad.indices) {
        CHECK(i < quad.vertices.size());
    }
    for (const ModelVertex& v : quad.vertices) {
        CHECK(std::abs(v.x) == 1.0f);
        CHECK(std::abs(v.y) == 1.0f);
    }
}

TEST_CASE("Smoke and mist: mist sites follow the rivers, deterministically") {
    std::vector<RiverVertex> river;
    for (int i = 0; i <= 100; ++i) {
        for (const float side : {-1.0f, 1.0f}) {
            RiverVertex v;
            v.x = 10.0f + static_cast<float>(i);
            v.y = 20.0f;
            v.tx = 1.0f;
            v.half_width = 1.0f;
            v.along = static_cast<float>(i);
            v.side = side;
            river.push_back(v);
        }
    }
    pat::mapdata::GenParams gp;
    gp.width = 64;
    gp.height = 64;
    gp.province_count = 4;
    gp.seed = 1;
    gp.threads = 1;
    const pat::mapdata::MapData map = pat::mapdata::generate_map(gp);
    const std::vector<MistSite> a = layout_mist_sites(map, river);
    const std::vector<MistSite> b = layout_mist_sites(map, river);
    REQUIRE(a.size() == b.size());
    // One patch per kMistSpacing along 100 texels, from the left bank only.
    CHECK(a.size() >= 15);
    CHECK(a.size() <= 18);
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].x == b[i].x);
        CHECK(a[i].seed == b[i].seed);
        CHECK(a[i].y == 20.0f);
        CHECK(a[i].kind == 0.0f);
        CHECK(a[i].seed >= 0.0f);
        CHECK(a[i].seed <= 1.0f);
    }
    CHECK(layout_mist_sites(map, {}).size() <= kMaxMistSites);
}
