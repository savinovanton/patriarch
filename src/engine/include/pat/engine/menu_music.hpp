#pragma once

#include "pat/core/result.hpp"

#include <filesystem>
#include <memory>

namespace pat::engine {

/// Shared menu/campaign music and interface mixer, using one audio device.
/// Public methods and destruction belong to the main thread. Missing optional assets are silent.
class MenuMusic {
public:
    enum class Scene { Stopped, Menu, Campaign };
    enum class Sound { Click, Pause, Resume, Speed, Paper, Confirm, Count };

    struct Volume {
        int master = 100;
        int music = 100;
        bool mute_unfocused = false;
        bool focused = true;
        int interface_volume = 100;

        [[nodiscard]] float gain() const;
        [[nodiscard]] float interface_gain() const;
    };

    struct Assets {
        std::filesystem::path menu;
        std::filesystem::path campaign;
        std::filesystem::path interface_directory;
    };

    [[nodiscard]] static core::Result<std::unique_ptr<MenuMusic>> create(const std::filesystem::path& path,
                                                                         const Volume& volume);
    [[nodiscard]] static core::Result<std::unique_ptr<MenuMusic>> create(const Assets& assets,
                                                                         const Volume& volume);
    ~MenuMusic();

    void set_volume(const Volume& volume);
    void set_menu_visible(bool visible);
    /// Crossfades without resetting a track that is already playing. Stopped fades both tracks out.
    void set_scene(Scene scene);
    /// Requests one interface cue. Repeated requests before the next callback coalesce.
    void play(Sound sound);
    /// Includes scene-exit fades, even while muted; false when stopped or stream submission fails.
    [[nodiscard]] bool playing() const;

private:
    struct Impl;
    explicit MenuMusic(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::engine
