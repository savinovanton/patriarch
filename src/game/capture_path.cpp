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

/// PCHIP slope at key `i` of the values `v` at times `t` (Fritsch-Carlson): zero at the ends and at turning
/// points.
float pchip_slope(const std::vector<float>& t, const std::vector<float>& v, std::size_t i) {
    const std::size_t n = t.size();
    if (i == 0 || i + 1 == n) {
        return 0.0f;
    }
    const float h0 = t[i] - t[i - 1];
    const float h1 = t[i + 1] - t[i];
    const float s0 = (v[i] - v[i - 1]) / h0;
    const float s1 = (v[i + 1] - v[i]) / h1;
    if (s0 * s1 <= 0.0f) {
        return 0.0f;
    }
    const float w1 = 2.0f * h1 + h0;
    const float w2 = h1 + 2.0f * h0;
    return (w1 + w2) / (w1 / s0 + w2 / s1);
}

/// Value at time `x` of the PCHIP curve through (t, v).
float pchip_eval(const std::vector<float>& t, const std::vector<float>& v, float x) {
    const std::size_t n = t.size();
    if (x <= t.front()) {
        return v.front();
    }
    if (x >= t.back()) {
        return v.back();
    }
    std::size_t i = 0;
    while (i + 2 < n && x >= t[i + 1]) {
        ++i;
    }
    const float h = t[i + 1] - t[i];
    const float s = (x - t[i]) / h;
    const float s2 = s * s;
    const float s3 = s2 * s;
    const float m0 = pchip_slope(t, v, i) * h;
    const float m1 = pchip_slope(t, v, i + 1) * h;
    return (2.0f * s3 - 3.0f * s2 + 1.0f) * v[i] + (s3 - 2.0f * s2 + s) * m0 +
           (-2.0f * s3 + 3.0f * s2) * v[i + 1] + (s3 - s2) * m1;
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

CameraFlight::CameraFlight(std::vector<content::CapturePose> keys,
                           std::vector<float> times,
                           std::vector<float> days)
    : keys_(std::move(keys)), times_(std::move(times)), days_(std::move(days)) {
    if (keys_.size() < 2 || times_.size() != keys_.size()) {
        times_.clear();
    }
    if (days_.size() != keys_.size()) {
        days_.clear();
    }
}

std::optional<float> CameraFlight::day_at(float u) const {
    if (times_.empty() || days_.empty()) {
        return std::nullopt;
    }
    const float x = std::clamp(u, 0.0f, 1.0f) * times_.back();
    std::size_t i = 0;
    while (i + 2 < times_.size() && x >= times_[i + 1]) {
        ++i;
    }
    const float s = std::clamp((x - times_[i]) / (times_[i + 1] - times_[i]), 0.0f, 1.0f);
    return days_[i] + (days_[i + 1] - days_[i]) * s;
}

content::CapturePose CameraFlight::sample(float u) const {
    if (keys_.empty()) {
        return {};
    }
    if (!times_.empty()) {
        const float x = std::clamp(u, 0.0f, 1.0f) * times_.back();
        const auto channel = [&](auto get) {
            std::vector<float> v;
            v.reserve(keys_.size());
            for (const content::CapturePose& k : keys_) {
                v.push_back(get(k));
            }
            return pchip_eval(times_, v, x);
        };
        content::CapturePose out;
        out.focus_x = channel([](const content::CapturePose& k) { return k.focus_x; });
        out.focus_y = channel([](const content::CapturePose& k) { return k.focus_y; });
        out.yaw_deg = channel([](const content::CapturePose& k) { return k.yaw_deg; });
        out.tilt_deg = channel([](const content::CapturePose& k) { return k.tilt_deg; });
        out.distance = std::exp(
            channel([](const content::CapturePose& k) { return std::log(std::max(k.distance, 1.0e-4f)); }));
        return out;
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
