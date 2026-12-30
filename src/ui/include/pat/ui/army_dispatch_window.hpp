#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/army_reports.hpp"
#include "pat/ui/army_views.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace Rml {
class ElementDocument;
}

namespace pat::ui {

enum class ArmyDispatchAction { Close, Back, Assault, SendToFront, RecallFromFront, FollowBulletin };

/// Identifiers are supplied by the bridge and returned unchanged after confirmation.
/// The host revalidates every command against the current simulation snapshot.
struct ArmyDispatchRequest {
    ArmyDispatchAction action = ArmyDispatchAction::Close;
    std::uint32_t target = 0;
    std::uint32_t regiment = 0;
    std::uint64_t revision = 0;
    bool operator==(const ArmyDispatchRequest&) const = default;
};

struct ArmyFrontSelection {
    std::uint32_t regiment = 0;
    std::string label;  ///< Empty means no regiment selected; identifier zero is valid.
    bool recall = false;
    std::string denial;
    std::uint64_t revision = 0;
    bool operator==(const ArmyFrontSelection&) const = default;
};

/// The host decides urgency, pause policy and the meaning of the follow-up target.
struct ArmyBulletinView {
    std::string title, date, summary, consequence, follow_label;
    std::uint32_t target = 0;
    bool operator==(const ArmyBulletinView&) const = default;
};

class ArmyDispatchWindow {
public:
    using Handler = std::function<void(ArmyDispatchRequest)>;

    [[nodiscard]] static core::Result<std::unique_ptr<ArmyDispatchWindow>>
    create(engine::UiContext& ui, const std::filesystem::path& document, const loc::Localizer& loc);
    ~ArmyDispatchWindow();

    void set_handler(Handler handler);
    void show(const BattleReportView& view);
    void show(const SiegeView& view);
    void show(const FrontView& view, const ArmyFrontSelection& selected = {});
    void show(const ArmyBulletinView& view);
    void close();
    [[nodiscard]] Rml::ElementDocument* document() const;
    [[nodiscard]] std::optional<Explanation> tooltip(std::string_view key) const;

private:
    struct Impl;
    explicit ArmyDispatchWindow(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
