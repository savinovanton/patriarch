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

enum class ArmyMusterMode { Regular, Levy, Commander };
inline constexpr std::uint32_t kArmyMusterNoSelection = std::numeric_limits<std::uint32_t>::max();

/// Entity values are opaque to the UI. No selection is distinct from explicitly detaching a commander.
struct ArmyMusterRequest {
    ArmyMusterMode mode = ArmyMusterMode::Regular;
    std::uint32_t army = 0;
    std::uint32_t province = kArmyMusterNoSelection;
    std::array<std::uint32_t, 4> composition{};
    std::uint32_t commander = kArmyMusterNoSelection;
    bool commander_selected = false;
    bool operator==(const ArmyMusterRequest&) const = default;
};

struct ArmyMusterOption {
    std::uint32_t id = kArmyMusterNoSelection;
    std::string name;
    std::string detail;
    std::string denial;
    bool operator==(const ArmyMusterOption&) const = default;
};

/// Exact, immutable confirmation terms. The game bridge checks these again before returning a command.
struct ArmyMusterView {
    ArmyMusterRequest request;
    std::uint64_t revision = 0;
    std::string title;
    std::string subtitle;
    std::string price;
    std::string strength;
    std::string location;
    std::string composition;
    std::string resources;
    std::string training;
    std::string limits;
    std::string consequences;
    std::string current_commander;
    std::string selected_commander;
    std::string denial;
    std::vector<ArmyMusterOption> provinces;
    std::vector<ArmyMusterOption> commanders;
    bool operator==(const ArmyMusterView&) const = default;
};

class ArmyMusterWindow {
public:
    using CloseHandler = std::function<void()>;
    using ChangeHandler = std::function<void(ArmyMusterRequest)>;
    using CommitHandler = std::function<void(ArmyMusterView)>;
    [[nodiscard]] static core::Result<std::unique_ptr<ArmyMusterWindow>>
    create(engine::UiContext&, const std::filesystem::path&, const loc::Localizer&);
    ~ArmyMusterWindow();
    void set_handlers(CloseHandler, ChangeHandler, CommitHandler);
    void show(const ArmyMusterView&);
    void close();
    [[nodiscard]] Rml::ElementDocument* document() const;

private:
    struct Impl;
    explicit ArmyMusterWindow(std::unique_ptr<Impl>);
    std::unique_ptr<Impl> impl_;
};
}  // namespace pat::ui
