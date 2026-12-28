#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/crisis_plots.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// The decision and its recorded outcome share a sheet. No random draw or prediction lives here.
class CoupWindow {
public:
    using Submit = std::function<bool(const CrisisRequest&)>;

    [[nodiscard]] static core::Result<std::unique_ptr<CoupWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~CoupWindow();
    CoupWindow(const CoupWindow&) = delete;
    CoupWindow& operator=(const CoupWindow&) = delete;

    void update(const CoupView& view);
    /// Report the command receipt after publishing its authoritative snapshot.
    void action_finished(bool accepted);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_action_handler(Submit handler);
    void set_close_handler(std::function<void()> handler);
    void set_plots_handler(std::function<void()> handler);
    void set_throne_handler(std::function<void()> handler);
    void set_journal_handler(std::function<void()> handler);
    /// Let the player advance one day to resolve a pending attempt while the sheet has paused time.
    void set_advance_handler(std::function<bool()> handler);

private:
    struct Impl;
    explicit CoupWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
