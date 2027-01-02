#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <string_view>

#include "../apps/spike/launch_sequence.hpp"
#include "ui_loc_fixture.hpp"

using namespace pat::spike;

TEST_CASE("Launch sequence: each packaged language supplies all startup captions without fallback") {
    auto texts = pat::test::load_alpha_localizer();
    for (const std::string_view language : {"ru", "en"}) {
        CAPTURE(language);
        const std::string_view chain[] = {language};
        REQUIRE(texts.set_chain(chain) == 1);
        for (const char* key : {"ui.startup.launching",
                                "ui.startup.map",
                                "ui.startup.renderer",
                                "ui.startup.interface",
                                "ui.startup.menu"}) {
            CAPTURE(key);
            REQUIRE(texts.resolves(key));
            CHECK_FALSE(texts.format(key).empty());
        }
    }
}

TEST_CASE("Launch sequence: tools and headless modes never create launch windows") {
    CHECK(has_launch_sequence({}));
    std::array<bool LaunchMode::*, 7> exclusions{&LaunchMode::hidden,
                                                 &LaunchMode::offscreen,
                                                 &LaunchMode::capture,
                                                 &LaunchMode::screenshot,
                                                 &LaunchMode::benchmark,
                                                 &LaunchMode::frame_limited,
                                                 &LaunchMode::no_ui};
    for (const auto exclusion : exclusions) {
        LaunchMode mode;
        mode.*exclusion = true;
        CHECK_FALSE(has_launch_sequence(mode));
    }
}

TEST_CASE("Launch sequence: a ready menu skips the large scene at every elapsed time") {
    CHECK_FALSE(launch_large_scene(0.0, false));
    CHECK_FALSE(launch_large_scene(0.89, false));
    CHECK(launch_large_scene(0.9, false));
    CHECK(launch_large_scene(60.0, false));
    for (const double seconds : {0.0, 0.9, 60.0}) {
        CHECK_FALSE(launch_large_scene(seconds, true));
    }
}

TEST_CASE("Launch sequence: the activity cue repeats smoothly rather than reaching completion") {
    CHECK(launch_activity(0.0) == doctest::Approx(0.0));
    CHECK(launch_activity(1.0) == doctest::Approx(1.0));
    CHECK(launch_activity(2.0) == doctest::Approx(0.0));
    for (int step = 0; step < 100; ++step) {
        const double seconds = static_cast<double>(step) / 30.0;
        CHECK(launch_activity(seconds) >= 0.0);
        CHECK(launch_activity(seconds) <= 1.0);
        CHECK(std::abs(launch_activity(seconds + 1.0 / 30.0) - launch_activity(seconds)) < 0.06);
    }
}

TEST_CASE("Launch sequence: the square card follows DPI and stays within the work area") {
    CHECK(launch_card_extent(1.0f, 1920, 1080) == 400);
    CHECK(launch_card_extent(1.5f, 2560, 1440) == 600);
    CHECK(launch_card_extent(2.0f, 3840, 2160) == 800);
    CHECK(launch_card_extent(2.0f, 640, 480) == 384);
    CHECK(launch_card_extent(1.0f, 0, 0) == 1);
}
