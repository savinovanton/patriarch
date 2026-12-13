#include "pat/engine/map_quality.hpp"

#include <doctest/doctest.h>

using namespace pat::engine;

TEST_CASE("map quality: medium leaves the style and the lighting as they are") {
    MapStyle style = winter_style_1703();
    MapLighting light = golden_hour_lighting();
    const MapStyle before = style;
    apply_map_quality(MapQuality::Medium, style, light);
    CHECK(style.painterly == before.painterly);
    CHECK(style.farmland == before.farmland);
    CHECK(style.outskirts == before.outskirts);
    CHECK(style.roads == before.roads);
    CHECK(style.smoke == before.smoke);
    CHECK(style.mist == before.mist);
    CHECK(style.wind == before.wind);
    CHECK(style.clouds == before.clouds);
    CHECK(style.forest_range == before.forest_range);
    CHECK(style.far_forest == before.far_forest);
    CHECK(style.detail_range == before.detail_range);
    CHECK(light.shadow_steps == golden_hour_lighting().shadow_steps);
}

TEST_CASE("map quality: low drops the costly effects and the distance, high stretches it") {
    MapStyle low = winter_style_1703();
    MapLighting low_light = golden_hour_lighting();
    apply_map_quality(MapQuality::Low, low, low_light);
    CHECK(low.painterly == 0.0f);
    CHECK(low.farmland == 0.0f);
    CHECK(low.outskirts == 0.0f);
    CHECK(low.roads > 0.0f);
    CHECK(low.roads < 1.0f);
    CHECK(low.smoke == 0.0f);
    CHECK(low.mist == 0.0f);
    CHECK(low.wind == 0.0f);
    CHECK(low.clouds == 0.0f);
    CHECK(low.forest_range < 1.0f);
    CHECK(low.far_forest == 0.0f);
    CHECK(low.detail_range < 1.0f);
    CHECK(low_light.shadow_steps < golden_hour_lighting().shadow_steps);
    // the look stays: grading, borders, rivers, forest and settlements are not part of the quality
    CHECK(low.grade == 1.0f);
    CHECK(low.borders);
    CHECK(low.forest == 1.0f);
    CHECK(low.settlements == 1.0f);

    MapStyle high = winter_style_1703();
    MapLighting high_light = golden_hour_lighting();
    apply_map_quality(MapQuality::High, high, high_light);
    CHECK(high.roads == 1.0f);
    CHECK(high.wind == 1.0f);
    CHECK(high.clouds == 1.0f);
    CHECK(high.forest_range > 1.0f);
    CHECK(high.far_forest == 1.0f);
    CHECK(high.detail_range > 1.0f);
    CHECK(high_light.shadow_steps > golden_hour_lighting().shadow_steps);
}

TEST_CASE("map quality: low draws exactly half the precipitation particles of each season") {
    MapLighting light;
    MapStyle medium = winter_style_1703();
    apply_map_quality(MapQuality::Medium, medium, light);
    MapStyle low = winter_style_1703();
    apply_map_quality(MapQuality::Low, low, light);
    CHECK(MapStyle{}.precipitation == 0.0f);
    CHECK(medium.precipitation == 1.0f);
    CHECK(low.precipitation == medium.precipitation);
    for (const auto kind : {PrecipitationKind::Snow, PrecipitationKind::Rain, PrecipitationKind::Drizzle}) {
        const auto full = precipitation_grid(kind, medium.half_precipitation_density);
        const auto half = precipitation_grid(kind, low.half_precipitation_density);
        CHECK(full.instance_count() > 0);
        CHECK(half.instance_count() * 2 == full.instance_count());
    }
    CHECK(precipitation_grid(PrecipitationKind::Drizzle, false).instance_count() <
          precipitation_grid(PrecipitationKind::Rain, false).instance_count());
}

TEST_CASE("map quality: menu indices and the shadow levels") {
    CHECK(map_quality_from_index(0) == MapQuality::Low);
    CHECK(map_quality_from_index(1) == MapQuality::Medium);
    CHECK(map_quality_from_index(2) == MapQuality::High);
    CHECK(map_quality_from_index(-5) == MapQuality::Low);
    CHECK(map_quality_from_index(9) == MapQuality::High);
    MapLighting light;
    light.shadow_steps = 24;
    apply_shadow_level(2, light);
    CHECK(light.shadow_steps == 24);
    apply_shadow_level(0, light);
    CHECK(light.shadow_steps == 0);
}
