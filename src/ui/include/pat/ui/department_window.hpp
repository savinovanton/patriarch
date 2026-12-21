#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

struct DepartmentOrderAmounts {
    std::int64_t money_kop = 0;
    std::int32_t influence_x100 = 0;
    std::int32_t favor_x100 = 0;
};

struct DepartmentOrder {
    int rubles = 0;
    int days = 0;
    bool available = false;
    std::string denial;  ///< Localized by the bridge, e.g. the unmet unrest threshold.
    /// Final price from the live preview, including any fees.
    std::optional<DepartmentOrderAmounts> cost = std::nullopt;
    /// Missing amounts computed by the same preview.
    std::optional<DepartmentOrderAmounts> shortfall = std::nullopt;
};

struct EducatorView {
    std::string heir;
    int education = 0;
    int opinion = 0;
    DepartmentOrder lessons;
    DepartmentOrder ties;
};

struct GovernorView {
    std::string province;
    int control = 0;
    int unrest = 0;
    int corruption_percent = 0;
    DepartmentOrder audit;
    DepartmentOrder pacify;
};

struct HostileSuccessorView {
    std::string office;
    std::string house;  ///< Genitive.
    bool gift_available = false;
    std::string gift_denial;
};

/// UI-D18. The bridge supplies localized names, dates, course/action names and effects.
/// The revision changes when the target, authority or terms of an action change.
struct DepartmentSnapshot {
    std::string seat;
    std::uint64_t revision = 0;
    std::string date;
    std::string holder;
    std::string course;
    std::string effects;
    std::variant<EducatorView, GovernorView, HostileSuccessorView> detail;
};

struct DepartmentPressure {
    int value = 0;
    std::string band;  ///< Localized by the bridge.
    int offices = 0;
    int noise = 0;
    int orders = 0;
    int favor = 0;
    std::string suspicion;  ///< Formatted signed monthly rate, without units.
    std::string envy;
};

enum class DepartmentAction { Lessons, Ties, Audit, Pacify, Gift };

/// Ask the host for an order preview or the gift dialog. Only the host submits commands.
struct DepartmentRequest {
    std::string seat;
    std::uint64_t revision;
    DepartmentAction action;
    std::uint64_t serial;
    bool operator==(const DepartmentRequest&) const = default;
};

class DepartmentWindow {
public:
    using Handler = std::function<void(DepartmentRequest)>;

    [[nodiscard]] static core::Result<std::unique_ptr<DepartmentWindow>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~DepartmentWindow();

    void set_handler(Handler handler);
    void show(const DepartmentSnapshot& snapshot);
    /// Release the input lock when a preview is dismissed or denied. Stale replies are ignored.
    bool finish(const DepartmentRequest& request);
    void close();

    /// Independent, non-interactive overlays. Cursor coordinates are in viewport pixels.
    void show_pressure(const DepartmentPressure& pressure, float cursor_x, float cursor_y);
    void hide_pressure();
    /// Losing the displayed seat also revokes its actions immediately.
    void show_loss(const std::string& seat, const std::string& office, int months_left);
    void hide_loss();

    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit DepartmentWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
