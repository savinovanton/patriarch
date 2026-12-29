#pragma once

#include "pat/core/result.hpp"
#include "pat/engine/ui.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/explanation.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Rml {
class ElementDocument;
}
namespace pat::ui {

enum class ArmyRosterPage { List, Inspector, Reports };
enum class ArmyRosterAction {
    None,
    Close,
    List,
    Inspect,
    Orders,
    Muster,
    Levy,
    Commander,
    Map,
    Reports,
    Report,
    Siege,
    Front
};

struct ArmyRosterRequest {
    ArmyRosterAction action = ArmyRosterAction::None;
    std::uint32_t target = 0;
    bool operator==(const ArmyRosterRequest&) const = default;
};

struct ArmyRosterLine {
    std::string title, detail;
    ArmyRosterRequest link{};
    Explanation explanation{};
};

struct ArmyRosterView {
    ArmyRosterPage page = ArmyRosterPage::List;
    std::string title, subtitle, stat_label, stat;
    std::string primary, secondary, empty, status;
    std::vector<ArmyRosterLine> entries, secondary_entries;
    std::array<ArmyRosterLine, 3> info{};
    std::array<ArmyRosterRequest, 6> actions{};
    std::uint32_t selection = 0;
};

class ArmyRosterWindow {
public:
    using Handler = std::function<void(ArmyRosterRequest)>;
    [[nodiscard]] static core::Result<std::unique_ptr<ArmyRosterWindow>>
    create(engine::UiContext&, const std::filesystem::path&, const loc::Localizer&);
    ~ArmyRosterWindow();
    void set_handler(Handler);
    void show(const ArmyRosterView&);
    void close();
    [[nodiscard]] const Explanation* tooltip(std::string_view key) const;
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit ArmyRosterWindow(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};

}  // namespace pat::ui
