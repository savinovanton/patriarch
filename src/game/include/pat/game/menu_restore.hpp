#pragma once

#include "pat/game/save_loader.hpp"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace pat::game {

/// A menu session owns the exact catalog behind its rows. Only the worker touches the file;
/// the UI starts or cancels a request and polls once per frame. The running game is never touched.
class MenuRestore {
public:
    MenuRestore(const std::filesystem::path& directory,
                content::SessionContent content,
                std::size_t province_count,
                bool ignore_content_hash = false);
    ~MenuRestore();
    MenuRestore(const MenuRestore&) = delete;
    MenuRestore& operator=(const MenuRestore&) = delete;

    /// Refresh the list when entering the pause menu or after a completed write.
    void refresh(const std::filesystem::path& directory);
    [[nodiscard]] std::span<const SaveEntry> entries() const { return entries_; }
    /// No id means Continue. An id is a catalog key, never a path supplied by the UI.
    void request(std::optional<std::string_view> id = {});
    void cancel();
    [[nodiscard]] std::optional<LoadProgress> progress() const;
    /// Returns each completed result once. A cancelled request never publishes a result.
    [[nodiscard]] std::unique_ptr<LoadResult> poll();

private:
    content::SessionContent content_;
    std::size_t province_count_;
    bool ignore_content_hash_;
    std::vector<SaveEntry> entries_;
    std::optional<std::filesystem::path> next_;
    std::atomic<bool> cancelled_{false};
    std::atomic<LoadProgress> progress_{LoadProgress{}};
    std::future<LoadResult> worker_;
};

}  // namespace pat::game
