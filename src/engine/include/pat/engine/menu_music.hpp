#pragma once

#include "pat/core/result.hpp"

#include <filesystem>
#include <memory>

namespace pat::engine {

/// One streamed menu theme. Public methods and destruction belong to the main thread.
class MenuMusic {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<MenuMusic>>
    create(const std::filesystem::path& path, int master_volume, int music_volume);
    ~MenuMusic();

    void set_volume(int master_volume, int music_volume);
    void set_menu_visible(bool visible);
    /// Includes the menu-exit fade; false when stopped or the audio device fails.
    [[nodiscard]] bool playing() const;

private:
    struct Impl;
    explicit MenuMusic(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::engine
