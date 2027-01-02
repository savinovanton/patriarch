#pragma once

#include "pat/game/menu_restore.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/sim/runner.hpp"
#include "pat/ui/pause_menu.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace pat::spike {

/// Owns the pause across the save dialog, settings and a cancellable restore. The host can replace
/// the runner on a successful restore, so the session keeps a reference to its owner.
class PauseSession {
public:
    PauseSession(std::unique_ptr<ui::PauseMenu> window,
                 ui::MenuWindow& menu,
                 game::MenuRestore& restore,
                 std::unique_ptr<sim::SimulationRunner>& runner,
                 std::filesystem::path directory,
                 const loc::Localizer& loc,
                 const data::ContentRegistry* registry,
                 std::function<void()> quit,
                 const content::ScenarioDefinition* campaign = nullptr);
    PauseSession(const PauseSession&) = delete;
    PauseSession& operator=(const PauseSession&) = delete;

    [[nodiscard]] bool active() const { return previous_.has_value(); }
    [[nodiscard]] ui::PauseMenu& window() const { return *window_; }
    void set_pause_handler(std::function<void(bool)> handler) { on_pause_ = std::move(handler); }
    void open();
    /// An order may have paused the game before the player requested exit.
    void request_quit(std::optional<sim::Speed> resume_speed = std::nullopt);
    void update();
    void restore_failed(std::string message);
    void restored();

private:
    void refresh();
    void snapshot();
    void load(const std::string& id);
    void save(const std::string& name, const std::string& overwrite_id);
    void return_to_menu();

    std::unique_ptr<ui::PauseMenu> window_;
    ui::MenuWindow& menu_;
    game::MenuRestore& restore_;
    std::unique_ptr<sim::SimulationRunner>& runner_;
    std::filesystem::path directory_;
    const loc::Localizer& loc_;
    const data::ContentRegistry* registry_;
    const content::ScenarioDefinition* campaign_;
    std::optional<sim::Speed> previous_;
    std::uint64_t version_ = 0;
    game::MenuSave save_;
    bool writing_ = false;
    std::function<void(bool)> on_pause_;
};

}  // namespace pat::spike
