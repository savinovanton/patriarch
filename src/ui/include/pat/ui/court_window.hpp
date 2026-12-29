#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/court_dialogs.hpp"
#include "pat/ui/court_view.hpp"

#include <cstddef>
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

enum class CourtAction { Petition, Withdraw, Gift };
struct CourtRequest {
    CourtAction action = CourtAction::Petition;
    CourtSelection selection{};
    std::uint32_t petition = 0;
    std::int64_t rubles = 0;
};

/// The court and the candidate list share one draft. Only a reviewed request reaches the host.
class CourtWindow {
public:
    using Submit = std::function<bool(const CourtRequest&)>;
    using Quote = std::function<std::optional<OfficeView>(const CourtSelection&)>;
    using GiftQuote = std::function<GiftSnapshot(std::size_t)>;

    [[nodiscard]] static core::Result<std::unique_ptr<CourtWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);

    ~CourtWindow();
    CourtWindow(const CourtWindow&) = delete;
    CourtWindow& operator=(const CourtWindow&) = delete;
    void update(const CourtView& view);
    void action_finished(bool accepted);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    void set_close_handler(std::function<void()> handler);
    void set_realm_handler(std::function<void()> handler);
    void set_throne_handler(std::function<void()> handler);
    void set_plots_handler(std::function<void()> handler);
    void set_servants_handler(std::function<void()> handler);
    void set_quote_handler(Quote handler);
    void set_gift_quote_handler(GiftQuote handler);
    void set_action_handler(Submit handler);

private:
    struct Impl;
    explicit CourtWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
