#pragma once

#include "pat/content/capture_content.hpp"
#include "pat/engine/camera.hpp"
#include "pat/engine/terrain.hpp"
#include "pat/sim/date.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// Camera flight of the capture mode (E5-A14, docs/dev/capture-howto.md): a Catmull-Rom curve through the
// poses of presets and a frame schedule on a deterministic clock. Nothing here reads a real clock or
// the GPU: the same poses, fps and seconds give the same pose of every frame on any machine, which is
// what makes a frame sequence reproducible (and testable without a window).

namespace pat::game {

/// Date used for the rendered season of a capture. Explicit --style winter retains the CLI date;
/// otherwise the preset date/season wins, falling back to the CLI date or the simulation.
[[nodiscard]] std::optional<sim::Date> capture_season_date(const content::CapturePreset& preset,
                                                           std::optional<sim::Date> cli_date,
                                                           bool style_winter);

/// A smooth camera path through key poses. Focus, yaw and tilt follow a uniform Catmull-Rom spline,
/// the distance follows it in logarithmic space (a zoom looks the same at any scale). The curve passes
/// through every key. An open path holds the first and last key at its ends; a closed one (`loop`)
/// continues from the last key back to the first.
class CameraFlight {
public:
    CameraFlight() = default;
    CameraFlight(std::vector<content::CapturePose> keys, bool loop);

    [[nodiscard]] std::size_t key_count() const noexcept { return keys_.size(); }
    [[nodiscard]] bool loop() const noexcept { return loop_; }

    /// Pose at the path parameter `u` in [0, 1] (clamped); u = 0 is the first key, and u = 1 the last one
    /// (an open path) or the first one again (a closed path).
    [[nodiscard]] content::CapturePose sample(float u) const;

private:
    std::vector<content::CapturePose> keys_;
    bool loop_ = false;
};

/// The frames of a flight: `fps` frames per second of video for `seconds`, on integer arithmetic.
struct FrameSchedule {
    std::int32_t fps = 60;
    std::int32_t frames = 1;  ///< Frame count (at least one).
    bool loop = false;        ///< The last frame is the one before the first again.

    /// `fps` is clamped to 1..240; the duration is rounded to milliseconds and the frame count to the
    /// nearest whole frame, at least one.
    [[nodiscard]] static FrameSchedule make(std::int32_t fps, float seconds, bool loop = false);

    /// Time of frame `index` in nanoseconds (exact: index * 1e9 / fps with integer division).
    [[nodiscard]] std::int64_t time_ns(std::int32_t index) const noexcept;
    /// The same in seconds for the animation of the map (water); computed from the integer nanoseconds.
    [[nodiscard]] float time_s(std::int32_t index) const noexcept;
    /// Position of frame `index` along the path in [0, 1], with a soft start and a soft stop.
    [[nodiscard]] float path_u(std::int32_t index) const noexcept;
    /// The same at a fractional frame position (the sub-frames of a supersampled teaser frame).
    [[nodiscard]] float path_u_at(double position) const noexcept;
};

/// Puts `camera` at `pose`: the focus and the distance scale with the map, the angles are in degrees.
void apply_pose(engine::OrbitCamera& camera,
                const content::CapturePose& pose,
                const engine::TerrainGeometry& geometry);

}  // namespace pat::game
