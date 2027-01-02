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
    CHECK_FALSE(window.has_input_focus());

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
    auto created = pat::engine::MenuMusic::create(missing, {});
    REQUIRE_FALSE(created.has_value());
    CHECK_FALSE(created.error().message.empty());
}

TEST_CASE("MenuMusic: mute follows focus and preserves the current volume") {
    pat::engine::MenuMusic::Volume volume{80, 65, true, false};
    CHECK(volume.gain() == 0.0f);

    volume.focused = true;
    CHECK(volume.gain() == doctest::Approx(0.52f));

    volume.focused = false;
    volume.master = 50;
    volume.music = 40;
    CHECK(volume.gain() == 0.0f);

    volume.mute_unfocused = false;
    CHECK(volume.gain() == doctest::Approx(0.2f));
    volume.mute_unfocused = true;
    CHECK(volume.gain() == 0.0f);

    volume.focused = true;
    CHECK(volume.gain() == doctest::Approx(0.2f));
    volume.master = -1;
    CHECK(volume.gain() == 0.0f);
    volume.master = 200;
    CHECK(volume.gain() == doctest::Approx(0.4f));
}

TEST_CASE("MenuMusic: dummy device lifecycle, exit fade and rapid reopen") {
    // Select the dummy driver before SDL initializes its environment.
    const char* audio_driver = std::getenv("SDL_AUDIO_DRIVER");
    if (audio_driver == nullptr || std::string_view(audio_driver) != "dummy") {
        MESSAGE("Set SDL_AUDIO_DRIVER=dummy to exercise the audio lifecycle");
        return;
    }
    const auto asset = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "audio/music/before-the-council.opus";
    pat::engine::MenuMusic::Volume volume{100, 100, true, false};
    auto created = pat::engine::MenuMusic::create(asset, volume);
    REQUIRE(created.has_value());
    auto music = std::move(created).value();
    CHECK_FALSE(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    volume.focused = true;
    music->set_volume(volume);
    volume.focused = false;
    music->set_volume(volume);
    CHECK(music->playing());
    volume.focused = true;
    music->set_volume(volume);
    CHECK(music->playing());
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    music->set_menu_visible(false);
    CHECK(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    music->set_menu_visible(false);
    volume.focused = false;
    music->set_volume(volume);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (music->playing() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK_FALSE(music->playing());
    music->set_menu_visible(true);
    CHECK(music->playing());
    // Destruction while active must join the callback before freeing the decoder.
}

TEST_CASE("MenuMusic: interface volume is independent of music and follows master/focus") {
    pat::engine::MenuMusic::Volume volume{80, 0, true, true, 75};
    CHECK(volume.gain() == 0.0f);
    CHECK(volume.interface_gain() == doctest::Approx(0.6f));
    volume.music = 100;
    volume.interface_volume = 0;
    CHECK(volume.gain() == doctest::Approx(0.8f));
    CHECK(volume.interface_gain() == 0.0f);
    volume.interface_volume = 200;
    CHECK(volume.interface_gain() == doctest::Approx(0.8f));
    volume.interface_volume = -1;
    CHECK(volume.interface_gain() == 0.0f);
    volume.interface_volume = 75;
    volume.focused = false;
    CHECK(volume.gain() == 0.0f);
    CHECK(volume.interface_gain() == 0.0f);
    volume.mute_unfocused = false;
    CHECK(volume.interface_gain() == doctest::Approx(0.6f));
    volume.master = 0;
    CHECK(volume.gain() == 0.0f);
    CHECK(volume.interface_gain() == 0.0f);
}

TEST_CASE("MenuMusic: dummy device shares scenes and survives missing optional assets") {
    const char* audio_driver = std::getenv("SDL_AUDIO_DRIVER");
    if (audio_driver == nullptr || std::string_view(audio_driver) != "dummy") {
        return;
    }
    using Music = pat::engine::MenuMusic;
    const auto directory = std::filesystem::path(PATRIARCH_ASSETS_DIR) / "audio/music";
    Music::Assets assets{directory / "missing-menu.opus",
                         directory / "beyond-the-river.opus",
                         directory.parent_path() / "sfx"};
    auto created = Music::create(assets, {});
    REQUIRE(created.has_value());
    auto music = std::move(created).value();
    music->set_scene(Music::Scene::Campaign);
    CHECK(music->playing());
    // A rapid reversal retains the live track and never creates another device.
    music->set_scene(Music::Scene::Menu);
    music->set_scene(Music::Scene::Campaign);
    for (auto sound : {Music::Sound::Click,
                       Music::Sound::Pause,
                       Music::Sound::Resume,
                       Music::Sound::Speed,
                       Music::Sound::Paper,
                       Music::Sound::Confirm,
                       Music::Sound::Count}) {
        music->play(sound);
    }
    music->set_volume({0, 100, true, false, 100});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    music->set_scene(Music::Scene::Stopped);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (music->playing() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    CHECK_FALSE(music->playing());
    music->set_scene(Music::Scene::Campaign);
    CHECK(music->playing());
}
