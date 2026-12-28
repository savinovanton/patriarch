#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/servants_view.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

/// A reviewed candidate is identified by the market and slot, a dismissal by servant id.
class ServantsWindow {
public:
    using HireQuote = std::function<HireView(std::uint8_t, std::uint8_t)>;
    using FireQuote = std::function<FireView(std::uint32_t)>;
    using Hire = std::function<bool(const HireView&)>;
    using Fire = std::function<bool(const FireView&)>;

    [[nodiscard]] static core::Result<std::unique_ptr<ServantsWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~ServantsWindow();
    ServantsWindow(const ServantsWindow&) = delete;
    ServantsWindow& operator=(const ServantsWindow&) = delete;
    void update(const ServantsView& view);
    void action_finished(bool accepted);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    void set_close_handler(std::function<void()> handler);
    void set_court_handler(std::function<void()> handler);
    void set_hire_handlers(HireQuote quote, Hire submit);
    void set_fire_handlers(FireQuote quote, Fire submit);

private:
    struct Impl;
    explicit ServantsWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
