#pragma once

#include "pat/game/journal_view.hpp"
#include "pat/ui/journal_window.hpp"
#include "pat/ui/menu.hpp"

#include <functional>
#include <memory>
#include <optional>

#include "decision_submit.hpp"

namespace pat::content {
struct ScenarioDefinition;
}

namespace pat::spike {

/// Owns the client inbox, never the campaign or its speed. The host supplies the same review
/// boundary and the same decision queue as the court and the book of the house.
class JournalSession {
public:
    using Snapshot = std::shared_ptr<const sim::World>;
    struct Hooks {
        std::function<Snapshot()> latest;
        std::function<const sim::events::EventSet*()> events;
        std::function<sim::CommandContent()> rules;
        std::function<bool()> begin;
        std::function<void()> close;
        ui::JournalWindow::OpenEvent story;
        SubmitDecision submit;
        std::function<bool(const ui::JournalPreferences&)> save_local;
    };

    JournalSession(std::unique_ptr<ui::JournalWindow> window,
                   const loc::Localizer& strings,
                   const ui::SettingsModel& local,
                   const content::ScenarioDefinition* campaign,
                   Hooks hooks);
    JournalSession(const JournalSession&) = delete;
    JournalSession& operator=(const JournalSession&) = delete;

    [[nodiscard]] bool open(std::optional<std::uint32_t> notification = {});
    void publish(const sim::World& before, const sim::World& after);
    void update(float seconds, bool unobstructed);
    void reset();

private:
    const loc::Localizer& loc_;
    const ui::SettingsModel& local_;
    const content::ScenarioDefinition* campaign_;
    Hooks hooks_;
    std::unique_ptr<ui::JournalWindow> window_;
    std::optional<game::JournalDelivery> pending_;
    float remaining_ = 0.0f;

    const sim::events::EventSet& definitions() const;
    ui::JournalSnapshot inbox(const sim::World& world) const;
    bool mark_read(std::uint32_t through);
    bool apply(const ui::JournalPreferences& seen, const ui::JournalPreferences& desired);
};

}  // namespace pat::spike
