#pragma once

#include "pat/engine/events.hpp"

#include <cstdint>
#include <optional>
#include <vector>

#include "pause_session.hpp"

namespace pat::spike {

/// Hidden-window integration check. Use real Escape events and the same actions as the document.
/// Never confirm an overwrite, even if a caller points this test at a non-empty profile.
class PauseSmoke {
public:
    void input(std::vector<engine::Event>& events) const {
        if (stage_ == Stage::Open || stage_ == Stage::OpenLoad) {
            events.emplace_back(engine::event::Key{engine::scancode::escape, true, false, 0});
            events.emplace_back(engine::event::Key{engine::scancode::escape, false, false, 0});
        }
    }

    /// No value while the asynchronous save/restore is pending.
    std::optional<bool> advance(PauseSession& session, ui::MenuWindow& menu, sim::SimulationRunner& runner) {
        auto& window = session.window();
        if (runner.speed() != sim::Speed::Paused) {
            return false;
        }
        switch (stage_) {
            case Stage::Open:
                if (window.screen() != ui::PauseScreen::Pause || !menu.snapshot().saves.empty()) {
                    return false;
                }
                expected_ = runner.latest_snapshot()->compute_hash().total;
                window.press("settings");
                if (menu.screen() != ui::MenuScreen::Settings) {
                    return false;
                }
                menu.press_back();
                stage_ = Stage::Save;
                break;
            case Stage::Save:
                if (window.screen() != ui::PauseScreen::Pause) {
                    return false;
                }
                window.press("save");
                window.set_name("Pause smoke");
                window.press("submit");
                stage_ = Stage::Writing;
                break;
            case Stage::Writing:
                if (window.saving()) {
                    break;
                }
                if (!window.saved() || menu.snapshot().saves.size() != 1 ||
                    menu.snapshot().saves.front().name != "Pause smoke") {
                    return false;
                }
                window.press("submit");
                if (session.active()) {
                    return false;
                }
                runner.step(1);
                stage_ = Stage::Advance;
                break;
            case Stage::Advance:
                if (runner.latest_snapshot()->compute_hash().total != expected_) {
                    stage_ = Stage::OpenLoad;
                }
                break;
            case Stage::OpenLoad:
                window.press("load");
                window.pick(0);
                window.press("restore");
                stage_ = Stage::Loading;
                break;
            case Stage::Loading:
                if (!menu.visible() || menu.screen() != ui::MenuScreen::World) {
                    return false;
                }
                if (menu.world_ready()) {
                    menu.press_enter();
                    // The callback replaced the runner. Inspect the new one on the next frame.
                    stage_ = Stage::Check;
                }
                break;
            case Stage::Check:
                return !session.active() && !menu.visible() &&
                       runner.latest_snapshot()->compute_hash().total == expected_;
        }
        return std::nullopt;
    }

private:
    enum class Stage { Open, Save, Writing, Advance, OpenLoad, Loading, Check };
    Stage stage_ = Stage::Open;
    std::uint64_t expected_ = 0;
};

}  // namespace pat::spike
