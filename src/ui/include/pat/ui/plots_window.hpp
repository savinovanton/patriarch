#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/crisis_plots.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// Live plot review. The host owns the authoritative quote, validation and command receipts.
class PlotsWindow {
public:
    using Submit = std::function<bool(const CrisisRequest&)>;
    using Quote = std::function<CrisisControl(std::uint32_t, FamilyId, std::uint8_t, std::int16_t)>;

    [[nodiscard]] static core::Result<std::unique_ptr<PlotsWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~PlotsWindow();
    PlotsWindow(const PlotsWindow&) = delete;
    PlotsWindow& operator=(const PlotsWindow&) = delete;

    void update(const PlotListView& view);
    /// Report the command receipt after publishing its authoritative snapshot.
    void action_finished(bool accepted);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_action_handler(Submit handler);
    void set_quote_handler(Quote handler);
    void set_close_handler(std::function<void()> handler);
    void set_realm_handler(std::function<void()> handler);
    void set_throne_handler(std::function<void()> handler);
    /// Opens the separate review for a visible plot or its recorded outcome.
    void set_coup_handler(std::function<void(std::uint32_t)> handler);

private:
    struct Impl;
    explicit PlotsWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
