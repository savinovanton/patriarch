#include "pat/game/capture_path.hpp"

#include "pat/game/season.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace pat::game {

namespace {

constexpr float kPi = 3.14159265358979f;
/// How much of the soft start and stop is mixed into the linear progress of a flight (0 = constant speed,
/// 1 = smoothstep): the camera leaves and reaches the poses gently but keeps its speed between them.
constexpr float kEase = 0.6f;

float catmull_rom(float p0, float p1, float p2, float p3, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * (2.0f * p1 + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

}  // namespace

std::optional<sim::Date> capture_season_date(const content::CapturePreset& preset,
                                             std::optional<sim::Date> cli_date,
                                             bool style_winter) {
    if (style_winter && cli_date) {
        return cli_date;
    }
    if (preset.date) {
        return sim::Date::from_ymd(preset.date->year, preset.date->month, preset.date->day);
    }
    using content::CaptureSeason;
    if (preset.season != CaptureSeason::Auto) {
        const ui::Season season = preset.season == CaptureSeason::Winter   ? ui::Season::Winter
                                  : preset.season == CaptureSeason::Spring ? ui::Season::Spring
                                  : preset.season == CaptureSeason::Summer ? ui::Season::Summer
                                                                           : ui::Season::Autumn;
        return season_sample_date(season, 1703);
    }
    return cli_date;
}

CameraFlight::CameraFlight(std::vector<content::CapturePose> keys, bool loop)
    : keys_(std::move(keys)), loop_(loop && keys_.size() >= 2) {}

content::CapturePose CameraFlight::sample(float u) const {
    if (keys_.empty()) {
        return {};
    }
    if (keys_.size() == 1) {
        return keys_.front();
    }
    const auto n = static_cast<std::int64_t>(keys_.size());
    const std::int64_t segments = loop_ ? n : n - 1;
    const float scaled = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(segments);
    std::int64_t segment = std::min(static_cast<std::int64_t>(std::floor(scaled)), segments - 1);
    const float t = scaled - static_cast<float>(segment);
    const auto key = [&](std::int64_t i) -> const content::CapturePose& {
        if (loop_) {
            return keys_[static_cast<std::size_t>(((i % n) + n) % n)];
        }
        return keys_[static_cast<std::size_t>(std::clamp<std::int64_t>(i, 0, n - 1))];
    };
    const content::CapturePose& k0 = key(segment - 1);
    const content::CapturePose& k1 = key(segment);
    const content::CapturePose& k2 = key(segment + 1);
    const content::CapturePose& k3 = key(segment + 2);
    content::CapturePose out;
    out.focus_x = catmull_rom(k0.focus_x, k1.focus_x, k2.focus_x, k3.focus_x, t);
    out.focus_y = catmull_rom(k0.focus_y, k1.focus_y, k2.focus_y, k3.focus_y, t);
    out.yaw_deg = catmull_rom(k0.yaw_deg, k1.yaw_deg, k2.yaw_deg, k3.yaw_deg, t);
    out.tilt_deg = catmull_rom(k0.tilt_deg, k1.tilt_deg, k2.tilt_deg, k3.tilt_deg, t);
    const auto log_distance = [&](const content::CapturePose& k) {
        return std::log(std::max(k.distance, 1.0e-4f));
    };
    out.distance =
        std::exp(catmull_rom(log_distance(k0), log_distance(k1), log_distance(k2), log_distance(k3), t));
    return out;
}

FrameSchedule FrameSchedule::make(std::int32_t fps, float seconds, bool loop) {
    FrameSchedule schedule;
    schedule.fps = std::clamp<std::int32_t>(fps, 1, 240);
    const auto milliseconds = static_cast<std::int64_t>(std::llround(std::max(seconds, 0.0f) * 1000.0f));
    const std::int64_t frames = (static_cast<std::int64_t>(schedule.fps) * milliseconds + 500) / 1000;
    schedule.frames = static_cast<std::int32_t>(std::clamp<std::int64_t>(frames, 1, 1'000'000));
    schedule.loop = loop;
    return schedule;
}

std::int64_t FrameSchedule::time_ns(std::int32_t index) const noexcept {
    return static_cast<std::int64_t>(index) * 1'000'000'000LL / fps;
}

float FrameSchedule::time_s(std::int32_t index) const noexcept {
    return static_cast<float>(static_cast<double>(time_ns(index)) * 1.0e-9);
}

float FrameSchedule::path_u(std::int32_t index) const noexcept {
    return path_u_at(static_cast<double>(index));
}

float FrameSchedule::path_u_at(double position) const noexcept {
    const std::int32_t span = loop ? frames : frames - 1;
    if (span <= 0) {
        return 0.0f;
    }
    const float t = std::clamp(static_cast<float>(position) / static_cast<float>(span), 0.0f, 1.0f);
    if (loop) {
        return t;  // a closed path is endless: no stop at the seam
    }
    const float smooth = t * t * (3.0f - 2.0f * t);
    return t + (smooth - t) * kEase;
}

void apply_pose(engine::OrbitCamera& camera,
                const content::CapturePose& pose,
                const engine::TerrainGeometry& geometry) {
    camera.set_focus(geometry.width * pose.focus_x, geometry.height * pose.focus_y);
    camera.set_distance(geometry.width * pose.distance);
    camera.set_yaw(pose.yaw_deg * (kPi / 180.0f));
    camera.set_tilt_bias(pose.tilt_deg * (kPi / 180.0f));
}

}  // namespace pat::game
