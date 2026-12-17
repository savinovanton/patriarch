// Presets of the capture mode (E5-A14, docs/dev/capture-howto.md): the schemas `capture_preset` and
// `capture_flythrough`, the file data/capture/presets.pd and the builder of pat::content::CaptureSet.
// The camera path and the frames are tested in capture_path_test.cpp and renderer_test.cpp (engine build).

#include "pat/content/capture_content.hpp"
#include "pat/data/content_source.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace pat;
using pat::content::CaptureLighting;
using pat::content::CaptureMode;
using pat::content::CaptureSeason;
using pat::content::CaptureSetResult;
using pat::data::DirectorySource;
using pat::data::MemorySource;

namespace {

CaptureSetResult load_text(const std::string& text) {
    MemorySource source("capture");
    source.add("capture/test.pd", "format_version = 1\n" + text);
    return content::load_capture_content(source);
}

content::CaptureSet shipped_presets() {
    const DirectorySource dir{std::string(PATRIARCH_DATA_DIR) + "/capture"};
    const CaptureSetResult result = content::load_capture_content(dir);
    INFO((result.has_value() ? std::string() : content::format_errors(result.error())));
    REQUIRE(result.has_value());
    return result.value();
}

}  // namespace

TEST_CASE("Capture presets: Price of Power uses the political windows and their action buttons") {
    const auto set = shipped_presets();
    const auto* houses = set.find_ui_scene("power_alliance");
    const auto* brothers = set.find_ui_scene("power_brothers");
    const auto* tree = set.find_ui_scene("power_tree");
    REQUIRE(houses != nullptr);
    REQUIRE(brothers != nullptr);
    REQUIRE(tree != nullptr);
    CHECK(tree->seconds == doctest::Approx(7.0));
    CHECK(brothers->seconds == doctest::Approx(6.0));
    CHECK(houses->seconds == doctest::Approx(6.5));
    CHECK(tree->seconds + brothers->seconds == doctest::Approx(13.0));
    CHECK(tree->script.windows() == std::vector<std::string>{"family_tree"});
    CHECK(tree->preset_to == brothers->preset);
    const auto heir = tree->script.sample(2.6).pointer;
    CHECK(heir.down);
    CHECK(heir.to == "family_tree:#family-heir");
    const auto head = tree->script.sample(4.6).pointer;
    CHECK(head.down);
    CHECK(head.to == "family_tree:#family-head");
    CHECK(tree->script.sample(6.3).pointer.opacity == doctest::Approx(0.0f));
    CHECK(brothers->preset_to != tree->preset);
    const auto tree_fade = tree->script.sample(6.5).targets.at("family_tree");
    CHECK(tree_fade.visible);
    CHECK(tree_fade.opacity > 0.0f);
    CHECK(tree_fade.opacity < 1.0f);
    CHECK_FALSE(tree->script.sample(6.95).targets.at("family_tree").visible);
    CHECK_FALSE(brothers->script.sample(5.95).targets.at("feud").visible);
    // Every cue finishes inside its shot, including the final fade at 60 fps.
    for (const auto* scene : {tree, brothers, houses}) {
        INFO(scene->id);
        for (const auto& cue : scene->script.cues()) {
            CHECK(cue.at + cue.duration <= scene->seconds);
        }
    }
    CHECK(houses->script.windows() == std::vector<std::string>{"diplomacy"});
    CHECK(brothers->script.windows() == std::vector<std::string>{"feud"});
    CHECK(houses->preset_to == brothers->preset);
    const auto open = houses->script.sample(2.7).pointer;
    CHECK(open.down);
    CHECK(open.to == "diplomacy:#inbox");
    CHECK(houses->script.sample(5.3).pointer.to == "diplomacy:#agree");
    const auto choose = brothers->script.sample(4.7).pointer;
    CHECK(choose.down);
    CHECK(choose.to == "feud:#lower");
}

TEST_CASE("Capture presets: a preset is read with its look and defaults") {
    const CaptureSetResult result = load_text(R"(
capture_preset "full" {
    title = "Полный"
    focus_x = 0.25
    focus_y = 0.75
    distance = 0.0125
    yaw = -35
    tilt = -12.5
    date = 1703.02.05
    lighting = golden
    time = 16.5
    haze = 1.15
    capture_dof = 0.35
    mode = owners
    select = 7
    labels = no
    borders = yes
}
capture_preset "plain" {
}
capture_preset "summer" {
    season = summer
}
)");
    INFO((result.has_value() ? std::string() : content::format_errors(result.error())));
    REQUIRE(result.has_value());
    const content::CaptureSet& set = result.value();
    REQUIRE(set.presets.size() == 3);

    const content::CapturePreset* full = set.find_preset("full");
    REQUIRE(full != nullptr);
    CHECK(full->title == "Полный");
    CHECK(full->pose.focus_x == doctest::Approx(0.25f));
    CHECK(full->pose.focus_y == doctest::Approx(0.75f));
    CHECK(full->pose.distance == doctest::Approx(0.0125f).epsilon(0.001));
    CHECK(full->pose.yaw_deg == doctest::Approx(-35.0f));
    CHECK(full->pose.tilt_deg == doctest::Approx(-12.5f));
    REQUIRE(full->date.has_value());
    CHECK(*full->date == content::CaptureDate{1703, 2, 5});
    CHECK(full->lighting == CaptureLighting::Golden);
    REQUIRE(full->time_hour.has_value());
    CHECK(*full->time_hour == doctest::Approx(16.5f));
    REQUIRE(full->haze.has_value());
    CHECK(*full->haze == doctest::Approx(1.15f));
    REQUIRE(full->capture_dof.has_value());
    CHECK(*full->capture_dof == doctest::Approx(0.35f));
    CHECK(full->mode == CaptureMode::Owners);
    CHECK(full->select == 7);
    CHECK(full->labels == std::optional<bool>(false));
    CHECK(full->borders == std::optional<bool>(true));

    // Nothing given: the camera looks at the middle of the whole map, the look is left to the command line.
    const content::CapturePreset* plain = set.find_preset("plain");
    REQUIRE(plain != nullptr);
    CHECK(plain->pose == content::CapturePose{});
    CHECK_FALSE(plain->date.has_value());
    CHECK(plain->season == CaptureSeason::Auto);
    CHECK(plain->lighting == CaptureLighting::Auto);
    CHECK_FALSE(plain->time_hour.has_value());
    CHECK_FALSE(plain->haze.has_value());
    CHECK_FALSE(plain->capture_dof.has_value());
    CHECK(plain->mode == CaptureMode::Terrain);
    CHECK(plain->select == 0);
    CHECK_FALSE(plain->labels.has_value());
    CHECK_FALSE(plain->borders.has_value());

    CHECK(set.find_preset("summer")->season == CaptureSeason::Summer);
    CHECK(set.find_preset("missing") == nullptr);
}

TEST_CASE("Capture presets: flythroughs name their poses, bad data is an error with a position") {
    const CaptureSetResult ok = load_text(R"(
capture_preset "a" {
}
capture_preset "b" {
    focus_x = 0.9
}
capture_flythrough "ab" {
    poses = [ a, b, a ]
    seconds = 12.5
    loop = yes
}
)");
    INFO((ok.has_value() ? std::string() : content::format_errors(ok.error())));
    REQUIRE(ok.has_value());
    const content::CaptureFlythrough* flight = ok.value().find_flythrough("ab");
    REQUIRE(flight != nullptr);
    CHECK(flight->poses == std::vector<std::string>{"a", "b", "a"});
    CHECK(flight->seconds == doctest::Approx(12.5f));
    CHECK(flight->loop);

    const auto fails_with = [](const std::string& text, std::string_view needle) {
        const CaptureSetResult result = load_text(text);
        REQUIRE_FALSE(result.has_value());
        const std::string messages = content::format_errors(result.error());
        INFO(messages);
        CHECK(messages.find(needle) != std::string::npos);
    };
    fails_with("capture_preset \"a\" {}\ncapture_flythrough \"f\" { poses = [ a ] }\n", "at least two poses");
    fails_with("capture_preset \"a\" {}\ncapture_flythrough \"f\" { poses = [ a, nowhere ] }\n", "nowhere");
    fails_with("capture_preset \"a\" {}\ncapture_flythrough \"f\" { poses = [ a, a ] times = [ 0, 5, 9 ] }\n",
               "times must match the poses");
    fails_with("capture_preset \"a\" {}\ncapture_flythrough \"f\" { poses = [ a, a ] times = [ 1, 5 ] }\n",
               "start at 0");
    fails_with("capture_preset \"a\" { focus_x = 1.5 }\n", "out of range");
    fails_with("capture_preset \"a\" { mode = fog }\n", "unknown value");
    fails_with("capture_preset \"a\" { date = 1703.02.30 }\n", "Julian calendar");
    fails_with("capture_preset \"a\" { time = 25 }\n", "out of range");
    fails_with("capture_preset \"a\" { haze = -0.1 }\n", "out of range");
    fails_with("capture_preset \"a\" { capture_dof = 1.1 }\n", "out of range");
}

TEST_CASE("Capture presets: a timed flight reads times, date blending and ground smoothing") {
    const CaptureSetResult ok = load_text(R"(
capture_preset "a" {
    date = 1703.01.15
}
capture_preset "b" {
    date = 1703.07.15
}
capture_flythrough "ab" {
    poses = [ a, b ]
    times = [ 0, 7.5 ]
    blend_dates = yes
    ground_smooth = 3
}
)");
    INFO((ok.has_value() ? std::string() : content::format_errors(ok.error())));
    REQUIRE(ok.has_value());
    const content::CaptureFlythrough* flight = ok.value().find_flythrough("ab");
    REQUIRE(flight != nullptr);
    CHECK(flight->times == std::vector<float>{0.0f, 7.5f});
    CHECK(flight->seconds == doctest::Approx(7.5f));
    CHECK(flight->blend_dates);
    CHECK(flight->ground_smooth == doctest::Approx(3.0f));
}

TEST_CASE("Capture presets: the shipped file has the shots of the store pages and sound flights") {
    const content::CaptureSet set = shipped_presets();
    for (const char* name : {"winter_overview",
                             "golden_moscow",
                             "golden_volga",
                             "far_panorama",
                             "taiga",
                             "frozen_river",
                             "baikal",
                             "caucasus",
                             "kamchatka"}) {
        INFO(name);
        CHECK(set.find_preset(name) != nullptr);
    }
    const auto* panorama = set.find_preset("far_panorama");
    REQUIRE(panorama != nullptr);
    REQUIRE(panorama->capture_dof.has_value());
    CHECK(*panorama->capture_dof == 0.0f);
    CHECK(set.presets.size() >= 9);
    CHECK(std::ranges::is_sorted(set.presets, {}, &content::CapturePreset::id));
    for (const content::CapturePreset& preset : set.presets) {
        INFO(preset.id);
        CHECK_FALSE(preset.title.empty());
        CHECK(preset.pose.focus_x >= 0.0f);
        CHECK(preset.pose.focus_x <= 1.0f);
        CHECK(preset.pose.focus_y >= 0.0f);
        CHECK(preset.pose.focus_y <= 1.0f);
        CHECK(preset.pose.distance > 0.0f);
    }
    struct FlightLook {
        const char* name;
        float haze;
        float dof;
    };
    constexpr FlightLook looks[] = {
        {"city_flyover", 0.8f, 0.5f},
        {"river_pan", 1.15f, 0.35f},
        {"seasons_cycle", 0.85f, 0.0f},
    };
    for (const FlightLook& look : looks) {
        INFO(look.name);
        const content::CaptureFlythrough* flight = set.find_flythrough(look.name);
        REQUIRE(flight != nullptr);
        for (const std::string& pose : flight->poses) {
            INFO(pose);
            const content::CapturePreset* preset = set.find_preset(pose);
            REQUIRE(preset != nullptr);
            REQUIRE(preset->haze.has_value());
            CHECK(*preset->haze == doctest::Approx(look.haze));
            REQUIRE(preset->capture_dof.has_value());
            CHECK(*preset->capture_dof == doctest::Approx(look.dof));
        }
    }

    REQUIRE_FALSE(set.flythroughs.empty());
    for (const content::CaptureFlythrough& flight : set.flythroughs) {
        INFO(flight.id);
        CHECK(flight.poses.size() >= 2);
        for (const std::string& pose : flight.poses) {
            CHECK(set.find_preset(pose) != nullptr);
        }
        CHECK(flight.seconds > 0.0f);
    }
}
