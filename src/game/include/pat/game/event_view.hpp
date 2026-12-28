#pragma once

#include "pat/game/event_log_view.hpp"
#include "pat/game/event_option_view.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/event_window.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The bridge "snapshot -> UI" of the event engine (E11-T19, docs/dev/event-engine.md sections 10.4 and 10.5).
// Everything here only reads the world, the queue and the event definitions; a choice goes back to the world
// as the commands built below (ChooseEventOption, DeferEvent, AcknowledgeJournal), which the host submits.
// The window itself is UI-D07 (#262): it takes `EventView::window`.

namespace pat::game {

/// One modal event of the player, ready for `ui::EventWindow`.
struct EventView {
    sim::events::InstanceId instance = 0;
    sim::DynastyId recipient;
    ui::EventView window;
    /// Window position -> index of the option in the event (the options hidden by `show_if` have no row, and
    /// at most `ui::EventWindow::kMaxOptions` rows are shown).
    std::vector<std::uint8_t> option_map;
    sim::events::Urgency urgency = sim::events::Urgency::Important;
    std::uint8_t priority = 0;
    /// How many more times "later" is possible (DeferEvent), from the settings and the instance.
    std::uint8_t defer_left = 0;
};

/// The window of one Pending instance; nullopt for an unknown event, a row that is not Pending or an event
/// without a visible option. `names` is the same bundle explain_option takes (registry, entity resolver).
[[nodiscard]] std::optional<EventView> build_event_view(const loc::Localizer& loc,
                                                        const sim::events::TriggerEnv& env,
                                                        const sim::events::Catalog& catalog,
                                                        const sim::events::EventSet& set,
                                                        const sim::events::Instance& instance,
                                                        const EventOptionNames& names = {});

/// ChooseEventOption for the option at window position `position`; nullopt for a missing or unavailable
/// option. The simulation checks the option again when the command is applied.
[[nodiscard]] std::optional<sim::Command> choose_command(const EventView& view, std::size_t position);
/// DeferEvent; nullopt when no deferrals are left.
[[nodiscard]] std::optional<sim::Command> defer_command(const EventView& view);

struct NotificationFilter {
    std::optional<sim::events::JournalKind> kind = std::nullopt;
    std::optional<sim::events::Urgency> urgency = std::nullopt;
    bool unread_only = false;
    std::size_t limit = 0;  ///< 0: no limit; otherwise the first `limit` rows in the order below
};

struct NotificationRow {
    std::uint32_t seq = 0;
    sim::events::JournalKind kind = sim::events::JournalKind::Notify;
    sim::events::Urgency urgency = sim::events::Urgency::Info;
    bool unread = false;
    std::string date;
    std::string text;
    sim::events::EventKey key = 0;
    int age_days = 0;
};

/// The notification list: critical first, then important, then info; inside a class the newest first.
struct NotificationListView {
    std::vector<NotificationRow> rows;
    std::size_t total = 0;  ///< rows passing the filter, before `limit`
    /// Counts over the whole journal of the recipient, whatever the filter.
    std::size_t unread = 0;
    std::size_t unread_critical = 0;
};

[[nodiscard]] NotificationListView build_notification_list(const loc::Localizer& loc,
                                                           const sim::World& world,
                                                           const sim::events::EventSet& set,
                                                           sim::DynastyId recipient,
                                                           const NotificationFilter& filter = {});

/// AcknowledgeJournal through `seq` (a row's `seq`; everything older is acknowledged too).
[[nodiscard]] sim::Command acknowledge_command(sim::DynastyId recipient, std::uint32_t seq);

struct EventQueueView {
    /// The Pending events in the order of the queue; the host shows the first, the next one appears in the
    /// snapshot after the instance has gone.
    std::vector<EventView> modal;
    std::size_t deferred = 0;  ///< waiting for their day or for the next month
    std::size_t chosen = 0;    ///< answered, applied on the next pass
    std::uint16_t modal_this_month = 0;
    std::uint16_t modal_limit = 0;  ///< the monthly limit of windows (critical ones are outside it)
    /// The host pauses the game (speed 0): a Pending event with autopause or an unread critical notification.
    bool autopause_pending = false;
    NotificationListView notifications;
};

[[nodiscard]] EventQueueView build_event_queue(const loc::Localizer& loc,
                                               const sim::events::TriggerEnv& env,
                                               const sim::events::Catalog& catalog,
                                               const sim::events::EventSet& set,
                                               sim::DynastyId recipient,
                                               const NotificationFilter& filter = {},
                                               const EventOptionNames& names = {});

}  // namespace pat::game
