#pragma once

#include "pat/engine/renderer.hpp"

#include <algorithm>
#include <cmath>

namespace pat::engine {

/// Quality of the map style (E5-A13): the three settings of "Качество карты" in the menu
/// (`ui::SettingsModel::map_quality`: 0 low, 1 medium, 2 high). Medium is the reference look of the style and
/// changes nothing; Low switches the costly painterly effects off and shortens the distance of everything
/// that is drawn near the camera; High draws trees, buildings and smoke further away and marches longer
/// shadows.
enum class MapQuality { Low = 0, Medium = 1, High = 2 };

/// Index of the menu list (0..2, anything else is clamped) to a quality.
[[nodiscard]] constexpr MapQuality map_quality_from_index(int index) noexcept {
    return static_cast<MapQuality>(std::clamp(index, 0, 2));
}

/// What a quality does to the style. Strengths multiply the ones of the MapStyle (so an explicit
/// `--forest 0.5` stays a half of whatever the quality allows), the ranges multiply the draw distances.
struct MapQualityPreset {
    float painterly = 1.0f;     ///< x MapStyle::painterly (strokes, swirls, depth-of-field softening)
    float farmland = 1.0f;      ///< x MapStyle::farmland
    float smoke = 1.0f;         ///< x MapStyle::smoke
    float mist = 1.0f;          ///< x MapStyle::mist
    float forest_range = 1.0f;  ///< x MapStyle::forest_range (distance degradation of the trees)
    float detail_range = 1.0f;  ///< x MapStyle::detail_range (buildings, smoke, mist)
    float outskirts = 1.0f;     ///< x MapStyle::outskirts
    float roads = 1.0f;         ///< x MapStyle::roads (also fades with detail_range)
    float shadow_steps = 1.0f;  ///< x MapLighting::shadow_steps (ray march of the terrain shadows)
    float wind = 1.0f;          ///< x MapStyle::wind
    float clouds = 1.0f;        ///< x MapStyle::clouds
    bool half_precipitation_density = false;
    float far_forest = 1.0f;    ///< x MapStyle::far_forest (distant crown relief)
};

[[nodiscard]] constexpr MapQualityPreset map_quality_preset(MapQuality quality) noexcept {
    switch (quality) {
        case MapQuality::Low:
            return {0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.6f, 0.0f, 0.65f, 0.5f, 0.0f, 0.0f, true, 0.0f};
        case MapQuality::High:
            return {1.0f, 1.0f, 1.0f, 1.0f, 1.3f, 1.3f, 1.0f, 1.0f, 1.5f, 1.0f, 1.0f, false};
        case MapQuality::Medium:
            break;
    }
    return {};
}

/// Applies a quality to the style and lighting of one frame (a copy of the host's values: the quality can
/// change between frames). Medium returns them unchanged.
inline void apply_map_quality(MapQuality quality, MapStyle& style, MapLighting& light) noexcept {
    const MapQualityPreset p = map_quality_preset(quality);
    style.painterly *= p.painterly;
    style.farmland *= p.farmland;
    style.outskirts *= p.outskirts;
    style.smoke *= p.smoke;
    style.mist *= p.mist;
    style.roads *= p.roads;
    style.wind *= p.wind;
    style.clouds *= p.clouds;
    style.forest_range *= p.forest_range;
    style.far_forest *= p.far_forest;
    style.detail_range *= p.detail_range;
    style.half_precipitation_density |= p.half_precipitation_density;
    light.shadow_steps =
        static_cast<int>(std::lround(static_cast<float>(light.shadow_steps) * p.shadow_steps));
}

/// The menu list "Тени и освещение" (0 off, 1 low, 2 medium, 3 high) as a factor of the ray march steps of
/// the quality; medium is 1.
[[nodiscard]] constexpr float shadow_level_factor(int level) noexcept {
    constexpr float kFactors[4] = {0.0f, 0.5f, 1.0f, 1.5f};
    return kFactors[std::clamp(level, 0, 3)];
}

/// Applies the shadows level of the menu on top of the quality.
inline void apply_shadow_level(int level, MapLighting& light) noexcept {
    light.shadow_steps =
        static_cast<int>(std::lround(static_cast<float>(light.shadow_steps) * shadow_level_factor(level)));
}

}  // namespace pat::engine
