#include "pat/engine/menu_music.hpp"
#include "pat/engine/window.hpp"

#include <doctest/doctest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <thread>
#include <variant>
#include <vector>

namespace {

// Use SDL's offscreen "dummy" video driver so the test runs on machines without a display (CI).
void use_dummy_video_driver() {
#ifdef _WIN32
    _putenv_s("SDL_VIDEODRIVER", "dummy");
#else
    setenv("SDL_VIDEODRIVER", "dummy", 1);
#endif
}

}  // namespace

TEST_CASE("Window: create, query, resize-free event pump and close request") {
    use_dummy_video_driver();

    pat::engine::WindowDesc desc;
    desc.title = "Patriarch test window";
    desc.logical_width = 640;
    desc.logical_height = 360;
    desc.hidden = true;

    auto created = pat::engine::Window::create(desc);
    REQUIRE(created.has_value());
    pat::engine::Window window = std::move(created).value();

    CHECK(window.video_driver() == "dummy");
    const auto size = window.pixel_size();
    CHECK(size.w > 0);
    CHECK(size.h > 0);
    CHECK(window.display_scale() > 0.0f);

    window.set_title("Renamed");  // must not crash
    window.set_text_input(true);
    window.set_text_input(false);

    std::vector<pat::engine::Event> events;
    window.poll_events(events);
    // No spurious quit before a close request.
    for (const auto& e : events) {
        CHECK_FALSE(std::holds_alternative<pat::engine::event::Quit>(e));
    }

    events.clear();
    window.request_close();
    window.poll_events(events);
    bool quit = false;
    for (const auto& e : events) {
        quit = quit || std::holds_alternative<pat::engine::event::Quit>(e);
    }
    CHECK(quit);
}

TEST_CASE("Window: is movable and can be created again after destruction") {
    use_dummy_video_driver();

    pat::engine::WindowDesc desc;
    desc.hidden = true;
    for (int i = 0; i < 2; ++i) {
        auto first = pat::engine::Window::create(desc);
        REQUIRE(first.has_value());
        pat::engine::Window a = std::move(first).value();
        pat::engine::Window b = std::move(a);
        CHECK(b.pixel_size().w > 0);
    }
}

TEST_CASE("MenuMusic: missing file returns a recoverable error") {
    const auto missing = std::filesystem::path(__FILE__).parent_path() / "missing-menu-music.opus";
    auto created = pat::engine::MenuMusic::create(missing, 100, 100);
    REQUIRE_FALSE(created.has_value());
    CHECK_FALSE(created.error().message.empty());
}

TEST_CASE("MenuMusic: dummy device lifecycle, exit fade and rapid reopen") {
    // Select the dummy driver before SDL initializes its environment.
    const char* audio_driver = std::getenv("SDL_AUDIO_DRIVER");
    if (audio_driver == nullptr || std::string_view(audio_driver) != "dummy") {
        MESSAGE("Set SDL_AUDIO_DRIVER=dummy to exercise the audio lifecycle");
        return;
    }
    const auto asset = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "audio/music/before-the-council.opus";
    auto created = pat::engine::MenuMusic::create(asset, 100, 100);
    REQUIRE(created.has_value());
    auto music = std::move(created).value();
    CHECK_FALSE(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    music->set_volume(40, 50);
    music->set_volume(-1, 200);
    music->set_volume(100, 100);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    music->set_menu_visible(false);
    CHECK(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    music->set_menu_visible(false);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (music->playing() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK_FALSE(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    // Destruction while active must join the callback before freeing the decoder.
}
