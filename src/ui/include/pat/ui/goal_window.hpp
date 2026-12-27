#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/campaign_views.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Live goal overview and confirmation of a single goal selection.
class GoalWindow {
public:
    using Change = std::function<bool(std::uint8_t slot, const std::string& id)>;

    [[nodiscard]] static core::Result<std::unique_ptr<GoalWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~GoalWindow();
    GoalWindow(const GoalWindow&) = delete;
    GoalWindow& operator=(const GoalWindow&) = delete;

    void update(const GoalView& view);
    /// A queued change was rejected when the next simulation tick actually applied it.
    void change_rejected();
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    /// Slot zero is primary and slot one is secondary. True means the host queued the selection.
    void set_change_handler(Change handler);
    /// Fired only when the player dismisses the overview.
    void set_close_handler(std::function<void()> handler);

private:
    struct Impl;
    explicit GoalWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
