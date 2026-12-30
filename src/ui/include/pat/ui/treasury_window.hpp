#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace Rml {
class ElementDocument;
}
namespace pat::ui {

enum class TreasuryPage { Overview, Income, Expenses, Policy, TaxPrice, Projects, BuildPrice, CancelPrice };
inline constexpr std::uint32_t kNoEstate = std::numeric_limits<std::uint32_t>::max();

struct TreasurySelection {
    TreasuryPage page = TreasuryPage::Overview;
    std::uint32_t province = kNoEstate;
    /// Selected tax level, building kind or construction slot, according to page.
    std::uint8_t option = 0;
    bool operator==(const TreasurySelection&) const = default;
};

enum class TreasuryAction { None, Navigate, Confirm, Close };
struct TreasuryLink {
    TreasuryAction action = TreasuryAction::None;
    TreasurySelection destination{};
    bool operator==(const TreasuryLink&) const = default;
};

struct TreasuryRow {
    std::string text;
    TreasuryLink link{};
    /// Always readable explanation for a disabled option, empty for an enabled row.
    std::string denial{};
    bool operator==(const TreasuryRow&) const = default;
};

struct TreasurySection {
    std::string title;
    std::vector<TreasuryRow> rows;
    bool operator==(const TreasurySection&) const = default;
};

/// Frozen, already localized for the active player. Render only the actions offered here.
struct TreasuryView {
    TreasurySelection selection{};
    std::string title;
    std::string subtitle;
    std::string balance_label;
    std::string balance;
    std::string notice;
    std::array<TreasurySection, 3> sections{};
    std::vector<TreasuryRow> actions;
    bool operator==(const TreasuryView&) const = default;
};

class TreasuryWindow {
public:
    using Handler = std::function<void(TreasuryLink)>;
    [[nodiscard]] static core::Result<std::unique_ptr<TreasuryWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const std::filesystem::path& icons,
           const loc::Localizer& loc);
    ~TreasuryWindow();
    TreasuryWindow(const TreasuryWindow&) = delete;
    TreasuryWindow& operator=(const TreasuryWindow&) = delete;
    void set_handler(Handler handler);
    void update(const TreasuryView& view, bool pending = false);
    void show(bool visible);
    [[nodiscard]] bool visible() const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit TreasuryWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
