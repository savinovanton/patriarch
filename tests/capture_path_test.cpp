// Camera flight of the capture mode (E5-A14): the Catmull-Rom path through preset poses and the frame
// schedule on a deterministic clock. No window, no GPU: the frames of a flight must come out the same on
// any machine, which only holds when poses and times are pure functions of the frame number.

#include "pat/game/capture_path.hpp"
#include "pat/game/season.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using pat::content::CapturePose;
using pat::game::CameraFlight;
using pat::game::FrameSchedule;

namespace {

CapturePose pose(float x, float y, float distance, float yaw, float tilt) {
    CapturePose p;
    p.focus_x = x;
    p.focus_y = y;
    p.distance = distance;
    p.yaw_deg = yaw;
    p.tilt_deg = tilt;
    return p;
}

void check_same(const CapturePose& a, const CapturePose& b) {
    CHECK(a.focus_x == doctest::Approx(b.focus_x).epsilon(1e-5));
    CHECK(a.focus_y == doctest::Approx(b.focus_y).epsilon(1e-5));
    CHECK(a.distance == doctest::Approx(b.distance).epsilon(1e-5));
    CHECK(a.yaw_deg == doctest::Approx(b.yaw_deg).epsilon(1e-5));
    CHECK(a.tilt_deg == doctest::Approx(b.tilt_deg).epsilon(1e-5));
}

std::vector<CapturePose> sample_keys() {
    return {pose(0.5f, 0.5f, 0.62f, 0.0f, 0.0f),
            pose(0.2f, 0.4f, 0.0125f, 45.0f, -12.0f),
            pose(0.8f, 0.6f, 0.05f, -30.0f, -20.0f)};
}

}  // namespace

TEST_CASE("Camera flight: the curve passes through every key and holds the ends") {
    const std::vector<CapturePose> keys = sample_keys();
    const CameraFlight flight(keys, false);
    REQUIRE(flight.key_count() == 3);
    check_same(flight.sample(0.0f), keys[0]);
    check_same(flight.sample(0.5f), keys[1]);
    check_same(flight.sample(1.0f), keys[2]);
    check_same(flight.sample(-3.0f), keys[0]);  // out of range: clamped
    check_same(flight.sample(7.0f), keys[2]);
}

TEST_CASE("Camera flight: the zoom is smooth in log space and the path is continuous") {
    const CameraFlight flight(sample_keys(), false);
    // Between the whole-map pose and the close one the distance falls and never leaves the span of the keys.
    float previous = flight.sample(0.0f).distance;
    for (int i = 1; i <= 50; ++i) {
        const float u = static_cast<float>(i) / 100.0f;
        const float d = flight.sample(u).distance;
        CHECK(d <= previous + 1e-6f);
        CHECK(d >= 0.0125f * 0.9f);
        previous = d;
    }
    // No jumps: neighbouring samples are close (the sampling step is 1/1000 of the path).
    CapturePose last = flight.sample(0.0f);
    for (int i = 1; i <= 1000; ++i) {
        const CapturePose now = flight.sample(static_cast<float>(i) / 1000.0f);
        CHECK(std::abs(now.focus_x - last.focus_x) < 0.01f);
        CHECK(std::abs(now.yaw_deg - last.yaw_deg) < 1.5f);
        CHECK(std::abs(std::log(now.distance / last.distance)) < 0.1f);
        last = now;
    }
}

TEST_CASE("Camera flight: a closed path returns to the first key without a seam") {
    const std::vector<CapturePose> keys = sample_keys();
    const CameraFlight loop(keys, true);
    CHECK(loop.loop());
    check_same(loop.sample(0.0f), keys[0]);
    check_same(loop.sample(1.0f / 3.0f), keys[1]);
    check_same(loop.sample(2.0f / 3.0f), keys[2]);
    check_same(loop.sample(1.0f), keys[0]);
    // The speed is continuous over the seam: the step before the end and after the start are alike.
    const CapturePose before = loop.sample(1.0f - 0.001f);
    const CapturePose after = loop.sample(0.001f);
    CHECK(std::abs((keys[0].focus_x - before.focus_x) - (after.focus_x - keys[0].focus_x)) < 2e-3f);
}

TEST_CASE("Camera flight: one key is a still frame, no keys is the default pose") {
    const CapturePose only = pose(0.3f, 0.7f, 0.02f, 10.0f, -5.0f);
    const CameraFlight single({only}, false);
    check_same(single.sample(0.0f), only);
    check_same(single.sample(0.6f), only);
    CHECK(CameraFlight().sample(0.5f) == CapturePose{});
}

TEST_CASE("Frame schedule: integer time, no drift, soft ends") {
    const FrameSchedule s = FrameSchedule::make(60, 10.0f);
    CHECK(s.fps == 60);
    CHECK(s.frames == 600);
    CHECK(s.time_ns(0) == 0);
    CHECK(s.time_ns(60) == 1'000'000'000);
    CHECK(s.time_ns(1) == 16'666'666);  // truncated, never rounded to the real clock
    // An hour of video at 60 fps is exactly an hour: the time is index * 1e9 / fps, not a running sum.
    CHECK(s.time_ns(216'000) == 3'600'000'000'000LL);
    CHECK(s.time_s(120) == doctest::Approx(2.0f));

    CHECK(s.path_u(0) == 0.0f);
    CHECK(s.path_u(599) == doctest::Approx(1.0f));
    CHECK(s.path_u(300) == doctest::Approx(0.5f).epsilon(0.01));
    // The camera leaves its first pose gently: slower than constant speed at the start, and the progress
    // never goes back.
    CHECK(s.path_u(10) < 10.0f / 599.0f);
    float previous = 0.0f;
    for (std::int32_t i = 1; i < s.frames; ++i) {
        const float u = s.path_u(i);
        CHECK(u >= previous);
        previous = u;
    }

    const FrameSchedule other = FrameSchedule::make(30, 2.5f);
    CHECK(other.frames == 75);
    CHECK(FrameSchedule::make(10, 3.0f).frames == 30);
    // One frame at least, whatever the request; the frame rate is kept inside 1..240.
    CHECK(FrameSchedule::make(60, 0.0f).frames == 1);
    CHECK(FrameSchedule::make(60, 0.0f).path_u(0) == 0.0f);
    CHECK(FrameSchedule::make(0, 1.0f).fps == 1);
    CHECK(FrameSchedule::make(1000, 1.0f).fps == 240);
}

TEST_CASE("Frame schedule: the same request gives the same poses frame for frame") {
    const CameraFlight flight(sample_keys(), false);
    const FrameSchedule a = FrameSchedule::make(60, 5.0f);
    const FrameSchedule b = FrameSchedule::make(60, 5.0f);
    REQUIRE(a.frames == b.frames);
    for (std::int32_t i = 0; i < a.frames; i += 7) {
        CHECK(flight.sample(a.path_u(i)) == flight.sample(b.path_u(i)));  // bit for bit
        CHECK(a.time_s(i) == b.time_s(i));
    }

    // A closed path runs the whole circle in `frames` frames: the frame after the last is the first again.
    const FrameSchedule loop = FrameSchedule::make(30, 4.0f, true);
    CHECK(loop.path_u(0) == 0.0f);
    CHECK(loop.path_u(loop.frames) == doctest::Approx(1.0f));
    CHECK(loop.path_u(loop.frames - 1) < 1.0f);
}

TEST_CASE("Apply pose: focus and distance scale with the map, angles are in degrees") {
    pat::engine::CameraLimits limits;
    limits.map_width = 1000.0f;
    limits.map_height = 500.0f;
    limits.min_distance = 10.0f;
    limits.max_distance = 2000.0f;
    pat::engine::OrbitCamera camera(limits);
    pat::engine::TerrainGeometry geometry;
    geometry.width = 1000.0f;
    geometry.height = 500.0f;

    pat::game::apply_pose(camera, pose(0.25f, 0.5f, 0.2f, 90.0f, -10.0f), geometry);
    CHECK(camera.focus().x == doctest::Approx(250.0f));
    CHECK(camera.focus().y == doctest::Approx(250.0f));
    CHECK(camera.distance() == doctest::Approx(200.0f));
    CHECK(camera.yaw() == doctest::Approx(1.5707964f));

    // The tilt lowers the camera towards the horizon, 0 leaves the automatic pitch.
    pat::engine::OrbitCamera level(limits);
    pat::game::apply_pose(level, pose(0.25f, 0.5f, 0.2f, 90.0f, 0.0f), geometry);
    CHECK(camera.pitch() < level.pitch());
    CHECK(level.pitch() - camera.pitch() == doctest::Approx(10.0f * 3.14159265f / 180.0f).epsilon(1e-3));

    // The pose is absolute: applying it again changes nothing (the camera keeps no history).
    const pat::engine::Vec3 eye = camera.eye();
    pat::game::apply_pose(camera, pose(0.25f, 0.5f, 0.2f, 90.0f, -10.0f), geometry);
    CHECK(camera.eye().x == eye.x);
    CHECK(camera.eye().y == eye.y);
    CHECK(camera.eye().z == eye.z);
}

TEST_CASE("Capture style: explicit winter survives preset dates and seasons") {
    using namespace pat;
    const sim::Date winter = game::season_sample_date(ui::Season::Winter, 1703);
    const sim::Date summer = game::season_sample_date(ui::Season::Summer, 1703);
    content::CapturePreset preset;
    preset.date = content::CaptureDate{1703, 7, 15};
    const auto selected = game::capture_season_date(preset, winter, true);
    REQUIRE(selected.has_value());
    CHECK(*selected == winter);
    CHECK(game::season_look(*selected).winter == doctest::Approx(1.0f));

    // Default and --style auto keep the preset's season, including in a winter-starting game.
    CHECK(game::capture_season_date(preset, winter, false) == summer);
    CHECK(game::capture_season_date(preset, std::nullopt, false) == summer);
    preset.date.reset();
    preset.season = content::CaptureSeason::Summer;
    CHECK(game::capture_season_date(preset, winter, true) == winter);
    CHECK(game::capture_season_date(preset, winter, false) == summer);

    // A dated preset still wins over its season; an unspecified look keeps the CLI/simulation fallback.
    preset.date = content::CaptureDate{1703, 1, 15};
    CHECK(game::capture_season_date(preset, summer, false) == winter);
    preset.date.reset();
    preset.season = content::CaptureSeason::Auto;
    CHECK(game::capture_season_date(preset, winter, true) == winter);
    CHECK(game::capture_season_date(preset, summer, false) == summer);
    CHECK_FALSE(game::capture_season_date(preset, std::nullopt, false).has_value());
    // Later --season/--date flags retain their normal ordering even with --style winter.
    CHECK(game::capture_season_date(preset, summer, true) == summer);
}

TEST_CASE("Camera flight: a timed flight passes through the keys at their times with continuous speed") {
    const std::vector<CapturePose> keys = sample_keys();
    const CameraFlight flight(keys, {0.0f, 4.0f, 10.0f}, {100.0f, 150.0f, 250.0f});
    REQUIRE(flight.timed());
    CHECK(flight.duration() == doctest::Approx(10.0f));
    check_same(flight.sample(0.0f), keys[0]);
    check_same(flight.sample(0.4f), keys[1]);
    check_same(flight.sample(1.0f), keys[2]);
    // No overshoot: the focus stays between its keys and the speed has no jumps (no step above a few
    // percent).
    float previous = flight.sample(0.0f).focus_x;
    float previous_step = 0.0f;
    for (int i = 1; i <= 400; ++i) {  // the first segment: 0.5 down to 0.2
        const float x = flight.sample(static_cast<float>(i) / 1000.0f).focus_x;
        CHECK(x <= keys[0].focus_x + 1e-5f);
        CHECK(x >= keys[1].focus_x - 1e-5f);
        const float step = std::abs(x - previous);
        CHECK(std::abs(step - previous_step) < 0.01f);
        previous = x;
        previous_step = step;
    }
    // The season is linear between the dates of the keys.
    CHECK(flight.day_at(0.0f).value() == doctest::Approx(100.0f));
    CHECK(flight.day_at(0.2f).value() == doctest::Approx(125.0f));
    CHECK(flight.day_at(1.0f).value() == doctest::Approx(250.0f));
    CHECK_FALSE(CameraFlight(keys, false).day_at(0.5f).has_value());
}
