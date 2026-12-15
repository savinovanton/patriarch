#pragma once

#include "pat/content/capture_ui_script.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/core/result.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/data/content_source.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Presets of the capture mode (E5-A14, docs/dev/capture-howto.md): turns the `capture_preset` and
// `capture_flythrough` objects of data/capture/*.pd into plain structs for the spike. Only data is
// assembled here; the camera maths of a flight is pat::game (capture_path), the frame loop is the spike.
// Every problem is a pat::data::LoadError with `[root] file:line:column`; bad data never crashes.

namespace pat::content {

/// Camera pose of a shot. Positions are fractions of the map, so a preset fits any map size.
struct CapturePose {
    float focus_x = 0.5f;    ///< Look-at point, 0..1 of the map width.
    float focus_y = 0.5f;    ///< 0..1 of the map height (north at 0).
    float distance = 0.62f;  ///< Eye to point, in map widths (0.62 shows the whole map).
    float yaw_deg = 0.0f;    ///< Rotation around the point, degrees (0 looks north).
    float tilt_deg = 0.0f;   ///< Tilt over the automatic pitch, degrees (negative: towards the horizon).

    [[nodiscard]] bool operator==(const CapturePose&) const = default;
};

/// A Julian date given by a preset.
struct CaptureDate {
    std::int32_t year = 0;
    std::int32_t month = 1;
    std::int32_t day = 1;

    [[nodiscard]] bool operator==(const CaptureDate&) const = default;
};

enum class CaptureSeason : std::uint8_t { Auto, Winter, Spring, Summer, Autumn };
enum class CaptureLighting : std::uint8_t { Auto, Default, Golden };
/// The values match pat::engine::MapMode.
enum class CaptureMode : std::uint8_t { Terrain, Owners, Mood, Random };

struct CapturePreset {
    std::string id;
    std::string title;
    CapturePose pose;
    std::optional<CaptureDate> date;  ///< Wins over `season`.
    CaptureSeason season = CaptureSeason::Auto;
    CaptureLighting lighting = CaptureLighting::Auto;
    std::optional<float> time_hour;    ///< Solar hour 0..24 for the sun, when set.
    std::optional<float> haze;         ///< Distance haze scale, 0 = clear air.
    std::optional<float> capture_dof;  ///< Capture-only focus effect strength, 0..1.
    CaptureMode mode = CaptureMode::Terrain;
    std::int32_t select = 0;  ///< Selected province of the map, 0 = none.
    std::optional<bool> labels;
    std::optional<bool> borders;
};

struct CaptureFlythrough {
    std::string id;
    std::string title;
    std::vector<std::string> poses;  ///< Preset ids, at least two.
    float seconds = 10.0f;
    bool loop = false;
    /// Arrival time of every pose in seconds (same count as `poses`, strictly increasing, from 0): the flight
    /// is then timed (C1 monotone cubic through the poses at those times, constant speed between them; the
    /// clip length is the last time and `--seconds` rescales it). Empty: uniform spacing and soft ends as
    /// before.
    std::vector<float> times;
    /// The date of every pose (presets with a `date`) is interpolated over the flight, so the season changes
    /// continuously (timed flights only).
    bool blend_dates = false;
    /// Seconds of the window that smooths the ground height under the camera target; 0 = raw height per
    /// frame.
    float ground_smooth = 0.0f;
};

/// A teaser scene (docs/dev/capture-howto.md section 7): real game windows over the map, moved by a script
/// that exists only for the video. The camera starts at `preset` (which also gives the date, light, mode and
/// the selection) and drifts slowly to `preset_to` when it is set.
struct CaptureUiScene {
    std::string id;
    std::string title;
    std::string preset;     ///< id of a capture_preset
    std::string preset_to;  ///< id of a capture_preset to drift to, empty = the camera stays
    float seconds = 6.0f;
    UiScript script;
};

/// Presets, flights and scenes sorted by id.
struct CaptureSet {
    std::vector<CapturePreset> presets;
    std::vector<CaptureFlythrough> flythroughs;
    std::vector<CaptureUiScene> ui_scenes;

    [[nodiscard]] const CapturePreset* find_preset(std::string_view id) const noexcept;
    [[nodiscard]] const CaptureFlythrough* find_flythrough(std::string_view id) const noexcept;
    [[nodiscard]] const CaptureUiScene* find_ui_scene(std::string_view id) const noexcept;
};

using CaptureSetResult = core::Result<CaptureSet, std::vector<data::LoadError>>;

/// Builds the set from an already loaded registry (which must come from a load without errors).
[[nodiscard]] CaptureSetResult build_capture_set(const data::ContentRegistry& registry);

/// Loads `roots` (the folder data/capture of the base game, then mods) with content_schemas() and builds
/// the set. Errors of both stages come back in one list.
[[nodiscard]] CaptureSetResult load_capture_content(std::span<const data::ContentSource* const> roots);

/// Convenience for a single root.
[[nodiscard]] CaptureSetResult load_capture_content(const data::ContentSource& root);

}  // namespace pat::content
