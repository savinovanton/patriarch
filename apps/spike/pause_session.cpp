#include "pause_session.hpp"

#include "pat/core/log.hpp"
#include "pat/game/menu_save_view.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <utility>

namespace pat::spike {

PauseSession::PauseSession(std::unique_ptr<ui::PauseMenu> window,
                           ui::MenuWindow& menu,
                           game::MenuRestore& restore,
                           std::unique_ptr<sim::SimulationRunner>& runner,
                           std::filesystem::path directory,
                           const loc::Localizer& loc,
                           const data::ContentRegistry* registry,
                           std::function<void()> quit,
                           const content::ScenarioDefinition* campaign)
    : window_(std::move(window)), menu_(menu), restore_(restore), runner_(runner),
      directory_(std::move(directory)), loc_(loc), registry_(registry), campaign_(campaign) {
    ui::PauseActions actions;
    actions.resume = [this] {
        if (previous_) {
            runner_->set_speed(*previous_);
            previous_.reset();
            if (on_pause_) {
                on_pause_(false);
            }
        }
    };
    actions.settings = [this] {
        // Retain the normal settings stack, including its apply/discard dialog.
        menu_.open();
        menu_.press_item("settings");
    };
    actions.load_save = [this](const std::string& id) { load(id); };
    actions.save = [this](const std::string& name, const std::string& id) { save(name, id); };
    actions.main_menu = [this] { return_to_menu(); };
    actions.quit = std::move(quit);
    window_->set_actions(std::move(actions));
}

void PauseSession::refresh() {
    restore_.refresh(directory_);
    menu_.set_snapshot(game::menu_snapshot_from_catalog(restore_.entries(), loc_));
    snapshot();
}

void PauseSession::snapshot() {
    version_ = runner_->snapshot_version();
    const auto world = runner_->latest_snapshot();
    ui::PauseSnapshot view;
    view.catalog = menu_.snapshot();
    view.current = game::current_menu_save(*world, loc_, registry_, campaign_);
    view.same_save_scenario.reserve(view.catalog.saves.size());
    for (const auto& entry : restore_.entries()) {
        view.same_save_scenario.push_back(game::matches_manual_save_scenario(entry, *world));
    }
    if (const auto* goal = sim::game::goal(*world, sim::game::kPrimarySlot)) {
        const auto key = goal->goal == sim::game::Goal::Score ? std::string_view{"dynasty"}
                                                              : sim::game::goal_key(goal->goal);
        const auto& goals = menu_.new_game().goals;
        if (const auto row = std::ranges::find(goals, key, &ui::MenuGoal::id); row != goals.end()) {
            view.goal = row->title;
        }
    }
    window_->set_snapshot(view);
}

void PauseSession::open() {
    if (active() || menu_.visible()) {
        return;
    }
    previous_ = runner_->speed();
    runner_->set_speed(sim::Speed::Paused);
    refresh();
    window_->open();
    if (on_pause_) {
        on_pause_(true);
    }
}

void PauseSession::request_quit(std::optional<sim::Speed> resume_speed) {
    if (writing_ || menu_.visible()) {
        return;
    }
    const bool opening = !active();
    open();
    if (opening && active() && resume_speed) {
        previous_ = resume_speed;
    }
    window_->request_exit(true);
}

void PauseSession::return_to_menu() {
    previous_.reset();
    // Opening the pause menu and completing a write both refresh the catalogue.
    menu_.open();
}

void PauseSession::load(const std::string& id) {
    const auto& rows = menu_.snapshot().saves;
    const auto row = std::ranges::find(rows, id, &ui::MenuSave::id);
    if (row == rows.end() || !row->can_load()) {
        restore_failed(loc_.format("ui.menu.load.failed"));
        return;
    }
    const auto index = static_cast<std::size_t>(row - rows.begin());
    menu_.open(ui::MenuScreen::Load);
    menu_.press_save(index);
    menu_.press_load();
}

void PauseSession::restore_failed(std::string message) {
    menu_.close();
    refresh();
    window_->open_load(std::move(message));
}

void PauseSession::restored() {
    // The new runner is already paused. Never restore the old world's speed into it.
    previous_.reset();
    window_->close();
}

void PauseSession::save(const std::string& name, const std::string& overwrite_id) {
    if (writing_) {
        return;
    }
    const auto entries = restore_.entries();
    const auto row = std::ranges::find(entries, overwrite_id, &game::SaveEntry::file_stem);
    if (!overwrite_id.empty() && row == entries.end()) {
        window_->finish_save(false, loc_.format("ui.pause.write.conflict"));
        return;
    }
    const auto result = save_.begin_menu_save(runner_.get(),
                                              directory_,
                                              name,
                                              overwrite_id,
                                              registry_,
                                              overwrite_id.empty() ? nullptr : &*row,
                                              campaign_,
                                              &loc_);
    // A synchronous error carries the same disk classification as an asynchronous one.
    if (result == game::MenuSaveResult::Started || result == game::MenuSaveResult::Failed) {
        writing_ = true;
        return;
    }
    if (result == game::MenuSaveResult::ConfirmOverwrite ||
        (result == game::MenuSaveResult::Unavailable && !overwrite_id.empty())) {
        refresh();
        window_->finish_save(false, loc_.format("ui.pause.write.conflict"));
    } else if (result == game::MenuSaveResult::InvalidName) {
        window_->finish_save(false, loc_.format("ui.pause.write.invalid"));
    } else {
        window_->finish_save(false);
    }
}

void PauseSession::update() {
    if (!active()) {
        return;
    }
    if (writing_) {
        const auto status = save_.poll();
        if (status.state == game::SaveState::Done) {
            writing_ = false;
            refresh();
            window_->finish_save(true);
        } else if (status.state == game::SaveState::Failed) {
            writing_ = false;
            PAT_LOG_WARN("save", "Manual save failed: {}", status.message);
            std::string message;
            switch (status.error) {
                case game::SaveErrorClass::SlotChanged:
                    refresh();
                    message = loc_.format("ui.pause.write.conflict");
                    break;
                case game::SaveErrorClass::DiskFull:
                    message = loc_.format("ui.pause.write.full");
                    break;
                case game::SaveErrorClass::AccessDenied:
                    message = loc_.format("ui.pause.write.denied");
                    break;
                case game::SaveErrorClass::PathTooLong:
                    message = loc_.format("ui.pause.write.long");
                    break;
                default:
                    break;
            }
            window_->finish_save(false, std::move(message));
        }
    } else if (menu_.visible() && menu_.screen() == ui::MenuScreen::Main) {
        menu_.close();
        window_->open();
    } else if (menu_.visible() && menu_.screen() == ui::MenuScreen::Load) {
        // Back from the progress screen returns to the in-game list, not the startup list.
        menu_.close();
        window_->open_load();
    } else if (window_->screen() == ui::PauseScreen::Pause && version_ != runner_->snapshot_version()) {
        snapshot();  // A tick in flight when Esc was pressed has now published its final state.
    }
}

}  // namespace pat::spike
