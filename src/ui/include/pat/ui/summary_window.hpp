#pragma once

#include "pat/core/result.hpp"
#include "pat/ui/campaign_views.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::engine {
class UiContext;
}

namespace pat::loc {
class Localizer;
}

namespace pat::ui {

enum class SummaryAction { MainMenu, NewGame, Sandbox };

/// The modal campaign summary. The host owns the world and handles its navigation actions.
class SummaryWindow {
public:
    [[nodiscard]] static core::Result<std::unique_ptr<SummaryWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~SummaryWindow();
    SummaryWindow(const SummaryWindow&) = delete;
    SummaryWindow& operator=(const SummaryWindow&) = delete;

    void set_snapshot(const FinalScreenView& snapshot);
    void set_action_handler(std::function<void(SummaryAction)> handler);
    void show(bool shown);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    /// Applies focus after RmlUi has laid out a newly opened tab or record.
    void update();

private:
    struct Impl;
    explicit SummaryWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
