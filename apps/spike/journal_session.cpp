#include "journal_session.hpp"

#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <utility>

#include "succession_cards.hpp"

namespace pat::spike {

JournalSession::JournalSession(std::unique_ptr<ui::JournalWindow> window,
                               const loc::Localizer& strings,
                               const ui::SettingsModel& local,
                               const content::ScenarioDefinition* campaign,
                               Hooks hooks)
    : loc_(strings), local_(local), campaign_(campaign), hooks_(std::move(hooks)),
      window_(std::move(window)) {
    window_->set_close_handler(hooks_.close);
    window_->set_notice_handler([this](std::uint32_t seq) { return open(seq); });
    window_->set_event_handler([this](std::uint32_t instance) {
        if (!hooks_.story(instance))
            return false;
        window_->hide();
        return true;
    });
    window_->set_read_handler([this](std::uint32_t seq) { return mark_read(seq); });
    window_->set_apply_handler(
        [this](const auto& seen, const auto& desired) { return apply(seen, desired); });
}

const sim::events::EventSet& JournalSession::definitions() const {
    // Older short campaigns can have system notices without an installed literary event pack.
    static const sim::events::EventSet empty{};
    const auto* set = hooks_.events();
    return set ? *set : empty;
}

ui::JournalSnapshot JournalSession::inbox(const sim::World& world) const {
    return game::journal_snapshot(loc_, world, definitions(), story_names(loc_, world, campaign_));
}

bool JournalSession::open(std::optional<std::uint32_t> notification) {
    if (window_->visible() || !hooks_.begin())
        return false;
    const auto world = hooks_.latest();
    if (!world || !world->exists(sim::game::player_dynasty(*world))) {
        hooks_.close();
        return false;
    }
    reset();
    window_->show(
        inbox(*world), {local_.notifications, local_.pause_on_events, local_.tooltips, {}}, notification);
    return true;
}

bool JournalSession::mark_read(std::uint32_t through) {
    const auto world = hooks_.latest();
    if (!world)
        return false;
    const auto player = sim::game::player_dynasty(*world);
    if (!world->exists(player))
        return false;
    // The reviewed maximum only. Messages which arrive while processing the order remain unread.
    return hooks_.submit(game::acknowledge_command(player, through),
                         [this](const sim::RunnerDecision& result) {
                             const auto current = result.world ? result.world : hooks_.latest();
                             window_->finish_read(result.world && result.outcome == sim::Rejection::None,
                                                  current ? inbox(*current) : ui::JournalSnapshot{});
                         });
}

bool JournalSession::apply(const ui::JournalPreferences& seen, const ui::JournalPreferences& desired) {
    const auto finish = [this, seen, desired](bool accepted) {
        const bool changed =
            seen.channels != desired.channels || seen.pause != desired.pause || seen.hints != desired.hints;
        window_->finish_apply(accepted && (!changed || hooks_.save_local(desired)));
    };
    if (seen.rules == desired.rules) {
        finish(true);
        return true;
    }
    const auto world = hooks_.latest();
    if (!world)
        return false;
    auto content = hooks_.rules();
    content.events = &definitions().settings;
    const auto order = game::journal_settings_order(*world, content, seen.rules, desired.rules);
    if (!order)
        return false;
    return hooks_.submit(*order, [this, finish, desired](const sim::RunnerDecision& result) {
        bool accepted = false;
        if (result.world) {
            auto current = inbox(*result.world);
            accepted = result.outcome == sim::Rejection::None && current.rules == desired.rules;
            window_->update(std::move(current));
        }
        finish(accepted);
    });
}

void JournalSession::publish(const sim::World& before, const sim::World& after) {
    if (window_->visible()) {
        window_->update(inbox(after));
        return;
    }
    const auto next =
        game::journal_delivery(before, after, definitions(), local_.notifications, local_.pause_on_events);
    if (next && (!pending_ || !pending_->pause || next->pause))
        pending_ = next;
}

void JournalSession::update(float seconds, bool unobstructed) {
    if (window_->visible())
        return;
    if (window_->notice_visible()) {
        remaining_ -= seconds;
        if (!unobstructed || remaining_ <= 0.0f)
            window_->hide();
    }
    if (!unobstructed || !pending_)
        return;
    const auto request = *std::exchange(pending_, std::nullopt);
    const auto world = hooks_.latest();
    if (!world || sim::events::autopause_pending(*world))
        return;
    const auto list = inbox(*world);
    const auto selected = std::ranges::find_if(list.items, [&](const ui::JournalItem& item) {
        return item.kind != ui::JournalKind::Decision && item.id == request.seq && item.unread;
    });
    if (selected == list.items.end())
        return;
    if (request.pause) {
        (void)open(request.seq);
    } else {
        window_->show_notice(*selected);
        remaining_ = 5.0f;
    }
}

void JournalSession::reset() {
    window_->hide();
    remaining_ = 0.0f;
    pending_.reset();
}

}  // namespace pat::spike
