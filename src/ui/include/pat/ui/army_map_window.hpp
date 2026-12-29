#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/army_map_view.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// A transparent, non-modal map overlay. Receives only the bridge's visible military DTOs.
/// The UI never issues gameplay commands or discovers additional map information.
class ArmyMapWindow {
public:
    /// Framebuffer pixels, before UI density scaling. False means this point cannot be shown.
    using Projection = std::function<bool(std::uint32_t map_id, float& x, float& y)>;
    struct Handlers {
        std::function<void()> close, roster;
        std::function<void(std::uint32_t)> pick, siege, regiment;
    };

    [[nodiscard]] static core::Result<std::unique_ptr<ArmyMapWindow>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~ArmyMapWindow();

    void set_handlers(Handlers handlers);
    /// Publishes visible DTOs. An unavailable view hides the overlay and clears its hit targets.
    void show(const MapMarkersView& view);
    /// Call each frame after camera movement; the projection is not retained.
    void update(const Projection& projection);
    void close();
    [[nodiscard]] Rml::ElementDocument* document() const;
    [[nodiscard]] std::optional<Explanation> tooltip(std::string_view key) const;

private:
    struct Impl;
    explicit ArmyMapWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
