#include "pat/game/journal_view.hpp"

#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <cstdint>
#include <utility>

namespace pat::game {
namespace {
namespace ev = sim::events;

ui::JournalKind kind_of(ev::JournalKind kind) {
    switch (kind) {
        case ev::JournalKind::Notify:
            return ui::JournalKind::Notice;
        case ev::JournalKind::System:
            return ui::JournalKind::Official;
        case ev::JournalKind::Rumor:
            return ui::JournalKind::Rumour;
        case ev::JournalKind::Demoted:
            return ui::JournalKind::Demoted;
    }
    return ui::JournalKind::Notice;
}

ui::JournalPriority priority_of(ev::Urgency priority) {
    switch (priority) {
        case ev::Urgency::Critical:
            return ui::JournalPriority::Critical;
        case ev::Urgency::Important:
            return ui::JournalPriority::Important;
        case ev::Urgency::Info:
            return ui::JournalPriority::Info;
    }
    return ui::JournalPriority::Info;
}

ui::JournalTopic topic_of(const ev::EventSet& set, ev::EventKey key) {
    if (const auto* event = set.find(key)) {
        const auto& group = event->category;
        if (group == "economy")
            return ui::JournalTopic::Economy;
        if (group == "crisis" || group == "plot")
            return ui::JournalTopic::Crisis;
        if (group == "court" || event->type == ev::EventType::Court)
            return ui::JournalTopic::Court;
    }
    if (key == ev::event_key("journal.emperor_grave") || key == ev::event_key("journal.emperor_unwell"))
        return ui::JournalTopic::Crisis;
    for (std::uint8_t phase = 0; phase <= sim::crisis::kMaxPhase; ++phase)
        if (key == ev::event_key(sim::crisis::phase_text_key(phase)))
            return ui::JournalTopic::Crisis;
    return ui::JournalTopic::Other;
}

ui::JournalRules rules_of(const sim::World& world) {
    const auto& meta = world.event_state().meta;
    return {meta.frequency_permille, meta.anchors_enabled != 0};
}
}  // namespace

ui::JournalSnapshot journal_snapshot(const loc::Localizer& loc,
                                     const sim::World& world,
                                     const ev::EventSet& events,
                                     const EventOptionNames& names) {
    ui::JournalSnapshot view;
    const auto player = sim::game::player_dynasty(world);
    if (!world.exists(player))
        return view;

    static const auto catalog = ev::Catalog::standard();
    const auto env = ev::DispatchConfig{}.trigger_env(world);
    auto queue = build_event_queue(loc, env, catalog, events, player, {}, names);
    view.deferred = queue.deferred;
    view.chosen = queue.chosen;
    view.unread = queue.notifications.unread;
    view.pending = queue.modal.size();
    view.month_used = queue.modal_this_month;
    view.month_limit = queue.modal_limit;
    view.rules = rules_of(world);
    for (const auto rate : events.settings.frequency_choices)
        if (rate > 0 && rate <= ev::kMaxFrequencyPermille)
            view.frequencies.push_back(static_cast<std::uint16_t>(rate));
    view.items.reserve(queue.modal.size() + queue.notifications.rows.size());
    const auto& pending = world.event_state().queue;
    for (auto& decision : queue.modal) {
        const auto item = std::ranges::find(pending, decision.instance, &ev::Instance::instance);
        if (item == pending.end())
            continue;
        auto& event = decision.window;
        view.items.push_back({ui::JournalKind::Decision,
                              priority_of(decision.urgency),
                              topic_of(events, item->event_key),
                              decision.instance,
                              world.today() - item->fired_on,
                              true,
                              std::move(event.date),
                              std::move(event.title),
                              std::move(event.text)});
    }
    for (auto& row : queue.notifications.rows) {
        view.items.push_back({kind_of(row.kind),
                              priority_of(row.urgency),
                              topic_of(events, row.key),
                              row.seq,
                              row.age_days,
                              row.unread,
                              std::move(row.date),
                              {},
                              std::move(row.text)});
    }
    return view;
}

std::optional<JournalDelivery> journal_delivery(const sim::World& before,
                                                const sim::World& after,
                                                const ev::EventSet& events,
                                                const ui::JournalChannels& channels,
                                                bool allow_pause) {
    const auto first = before.event_state().meta.next_journal_seq;
    if (after.event_state().meta.next_journal_seq <= first)
        return {};
    const auto player = sim::game::player_dynasty(after);
    if (!after.exists(player) || player != sim::game::player_dynasty(before))
        return {};
    std::optional<JournalDelivery> result;
    for (const auto& entry : ev::player_journal(after, player)) {
        if (entry.seq < first || entry.read() ||
            entry.urgency <= static_cast<std::uint8_t>(ev::Urgency::Critical))
            continue;
        int mode = 0;
        switch (topic_of(events, entry.key)) {
            case ui::JournalTopic::Crisis:
                mode = channels.crisis;
                break;
            case ui::JournalTopic::Court:
                mode = channels.court;
                break;
            case ui::JournalTopic::Economy:
                mode = channels.economy;
                break;
            case ui::JournalTopic::Other:
                break;
        }
        if (mode == 0)
            continue;
        const bool pause = allow_pause && mode == 2;
        if (!result || (pause && !result->pause) || (pause == result->pause && entry.seq > result->seq))
            result = JournalDelivery{entry.seq, pause};
    }
    return result;
}

std::optional<sim::Command> journal_settings_order(const sim::World& world,
                                                   const sim::CommandContent& content,
                                                   const ui::JournalRules& reviewed,
                                                   const ui::JournalRules& desired) {
    const auto player = sim::game::player_dynasty(world);
    if (!world.exists(player) || reviewed != rules_of(world) || reviewed == desired)
        return std::nullopt;
    sim::cmd::SetEventSettings settings;
    settings.frequency_permille = desired.frequency_permille;
    settings.anchors_enabled = static_cast<std::uint8_t>(desired.anchors);
    sim::Command command{player, settings};
    if (!sim::validate(world, command, content, sim::CommandSource::External))
        return std::nullopt;
    return command;
}

}  // namespace pat::game
