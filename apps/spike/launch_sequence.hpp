#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace pat::engine {
class Window;
}

namespace pat::spike {

enum class LaunchStage { Map, Renderer, Interface, Menu };

struct LaunchMode {
    bool hidden = false;
    bool offscreen = false;
    bool capture = false;
    bool screenshot = false;
    bool benchmark = false;
    bool frame_limited = false;
    bool no_ui = false;
};

[[nodiscard]] constexpr bool has_launch_sequence(const LaunchMode& mode) noexcept {
    return !mode.hidden && !mode.offscreen && !mode.capture && !mode.screenshot && !mode.benchmark &&
           !mode.frame_limited && !mode.no_ui;
}

/// A time-based activity cue, never a measurement or prediction of loading progress.
[[nodiscard]] inline double launch_activity(double elapsed_seconds) noexcept {
    return (1.0 - std::cos(std::max(0.0, elapsed_seconds) * 3.141592653589793)) * 0.5;
}

/// No minimum display duration: a ready menu always wins over either launch scene.
[[nodiscard]] constexpr bool launch_large_scene(double elapsed_seconds, bool first_frame_ready) noexcept {
    return !first_frame_ready && elapsed_seconds >= 0.9;
}

[[nodiscard]] inline int launch_card_extent(float display_scale, int work_width, int work_height) noexcept {
    const int wanted = static_cast<int>(std::lround(400.0f * std::clamp(display_scale, 0.5f, 4.0f)));
    return std::max(1, std::min(wanted, std::min(work_width, work_height) * 4 / 5));
}

struct LaunchDesc {
    bool enabled = false;
    bool fullscreen = true;
    std::filesystem::path art_directory;
    std::filesystem::path font_directory;
    std::filesystem::path data_directory;
    std::string language = "ru";
};

/// Native presentation on its own message thread. It never uses SDL, RmlUi globals, or the game GPU
/// device. Destruction cancels and joins it on every early return. The main thread owns initialization.
class LaunchSequence {
public:
    explicit LaunchSequence(LaunchDesc desc);
    ~LaunchSequence();
    LaunchSequence(const LaunchSequence&) = delete;
    LaunchSequence& operator=(const LaunchSequence&) = delete;

    [[nodiscard]] bool enabled() const noexcept;
    [[nodiscard]] bool cancelled() const noexcept;
    void set_stage(LaunchStage stage) noexcept;
    /// Call only after end_frame() accepts the first completely prepared menu frame. Reveals the game
    /// window without taking focus from another app, then retires the native scenes asynchronously.
    /// An invisible-window success status is sufficient; a failed submission must keep the game hidden.
    void first_frame_presented(engine::Window& window);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::spike
