#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/crisis_throne.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Live throne and claim review. The host owns validation and command submission.
class ThroneWindow {
public:
    using Submit = std::function<bool(const CrisisRequest&)>;

    [[nodiscard]] static core::Result<std::unique_ptr<ThroneWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~ThroneWindow();
    ThroneWindow(const ThroneWindow&) = delete;
    ThroneWindow& operator=(const ThroneWindow&) = delete;

    void update(const ThroneView& view);
    /// The host reports the outcome after updating the panel from the authoritative snapshot.
    void action_finished(bool accepted);

    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_close_handler(std::function<void()> handler);
    void set_realm_handler(std::function<void()> handler);
    void set_plots_handler(std::function<void()> handler);
    /// True means the request was queued. While pending, the panel issues no further requests.
    void set_action_handler(Submit handler);

private:
    struct Impl;
    explicit ThroneWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
