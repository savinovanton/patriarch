#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/crisis_views.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Live realm stability, crisis conditions and the sovereign's agenda.
class RealmWindow {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<RealmWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~RealmWindow();
    RealmWindow(const RealmWindow&) = delete;
    RealmWindow& operator=(const RealmWindow&) = delete;

    void update(const RealmStateView& view);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_close_handler(std::function<void()> handler);
    void set_throne_handler(std::function<void()> handler);
    void set_plots_handler(std::function<void()> handler);
    /// Opens the host's decision review for the ready plot from the latest snapshot.
    void set_coup_handler(std::function<void(std::uint32_t)> handler);

private:
    struct Impl;
    explicit RealmWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
