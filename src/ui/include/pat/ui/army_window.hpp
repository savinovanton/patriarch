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
#include <vector>

namespace Rml {
class ElementDocument;
}
namespace pat::ui {

enum class ArmyOrderKind { Move, Siege, Merge, Split, Dismiss };

/// The bridge provides the exact target and the localized preview from validation.
/// A disabled order may still be inspected but cannot be submitted.
struct ArmyOrderPreview {
    ArmyOrderKind kind = ArmyOrderKind::Move;
    std::string target;
    int infantry = 0;
    std::string primary_title;
    std::string primary;
    std::string secondary_title;
    std::string secondary;
    std::string explanation;
    std::string warning;
    std::string denial;
};

struct ArmyOrderRequest {
    std::string regiment;
    std::uint64_t revision;
    ArmyOrderKind kind;
    std::string target;
    int infantry;
    std::uint64_t serial;
    bool operator==(const ArmyOrderRequest&) const = default;
};

/// An accepted result, never predicted from a click.
struct ArmyOrderReceipt {
    std::string subtitle;
    std::string primary_title;
    std::string primary;
    std::string secondary;
    std::string explanation;
};

struct ArmyCommander {
    std::string name;
    std::string subtitle;
    int military = 0;
    std::string other_skills;
    std::string traits;
    std::string honor;
    std::string office;
    std::string eligibility;
    std::string initials;
    std::string portrait;  ///< Optional trusted art-relative filename, as on house selection.
};

struct ArmyReport {
    std::string id;
    std::string title;
    std::string summary;
    bool victory = false;
};

struct ArmySnapshot {
    std::string regiment;
    std::uint64_t revision = 0;
    std::string title;
    std::string subtitle;
    int strength = 0;
    int morale = 0;
    int supply = 0;
    std::string composition;
    std::string commander_summary;
    std::optional<ArmyCommander> commander;
    std::string order_subtitle;
    std::vector<ArmyOrderPreview> previews;
    std::vector<ArmyReport> reports;  ///< Newest first. Preserve the journal's order.
};

class ArmyWindow {
public:
    using OrderHandler = std::function<void(ArmyOrderRequest)>;
    using ReportHandler = std::function<void(std::string report_id)>;

    [[nodiscard]] static core::Result<std::unique_ptr<ArmyWindow>>
    create(engine::UiContext& ui,
           const std::filesystem::path& document,
           const loc::Localizer& loc,
           const std::filesystem::path& art = "assets/ui/patriarch/art");
    ~ArmyWindow();

    void set_handlers(OrderHandler order, ReportHandler report);
    /// Return to the roster only on a user-initiated exit, never on a host reset.
    void set_return_handler(std::function<void()> handler);
    /// With no destination selected, Move opens the host's map, never a default province.
    void set_destination_handler(std::function<void()> handler);
    void show_destination(const ArmySnapshot& snapshot);
    /// Change revision on any change to the order terms or available targets.
    void show(const ArmySnapshot& snapshot);
    void close();
    bool accept(const ArmyOrderRequest& request, const ArmyOrderReceipt& result);
    bool reject(const ArmyOrderRequest& request, const std::string& reason);
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit ArmyWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
