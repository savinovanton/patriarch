#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

// Schema of the capture mode of the spike (E5-A14, docs/dev/capture-howto.md): named camera poses for
// store screenshots and the camera flights of a trailer. It describes data/capture/*.pd and is registered
// by content_schemas(). The module depends on core only: turning the loaded objects into
// pat::content::CaptureSet is the job of the pat::content module (src/content).

namespace pat::data {

/// A named shot: camera pose, date or season, light and the map mode. Many objects.
inline constexpr std::string_view kCapturePresetKind = "capture_preset";
/// A camera flight through a list of presets. Many objects.
inline constexpr std::string_view kCaptureFlythroughKind = "capture_flythrough";

/// A teaser scene: real game windows over the map, moved by a script of cues. Many objects.
inline constexpr std::string_view kCaptureUiSceneKind = "capture_ui_scene";

/// Map modes a preset can ask for, in the order of pat::engine::MapMode.
inline constexpr std::string_view kCaptureModes[] = {"terrain", "owners", "mood", "random"};
/// Seasons a preset can ask for; `auto` leaves the date of the simulation (or --season) alone.
inline constexpr std::string_view kCaptureSeasons[] = {"auto", "winter", "spring", "summer", "autumn"};
/// Lighting of a preset; `auto` follows the season (the golden hour while the map is winter).
inline constexpr std::string_view kCaptureLightings[] = {"auto", "default", "golden"};

/// Registers `capture_preset`, `capture_flythrough` and `capture_ui_scene` in `set`.
void add_capture_schemas(SchemaSet& set);

}  // namespace pat::data
