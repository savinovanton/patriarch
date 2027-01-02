#include "pat/game/event_view.hpp"

#include "pat/game/character_portraits.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <span>
#include <string_view>

namespace pat::game {
namespace {

namespace ev = sim::events;
using loc::Arg;

std::string_view kind_id(ev::EventType type) noexcept {
    switch (type) {
        case ev::EventType::Personal:
            return "personal";
        case ev::EventType::Family:
            return "family";
        case ev::EventType::Provincial:
            return "provincial";
        case ev::EventType::Court:
            return "court";
        case ev::EventType::Imperial:
            return "imperial";
        case ev::EventType::Church:
            return "church";
        case ev::EventType::Military:
            return "war";
        case ev::EventType::Background:
        case ev::EventType::Hidden:
            break;
    }
    return "other";
}

std::string optional_text(const loc::Localizer& loc, const std::string& key, std::span<const Arg> args) {
    return key.empty() || !loc.resolves(key) ? std::string{} : loc.format(key, args);
}

std::string
speaker_role(const loc::Localizer& loc, const sim::World& world, sim::DynastyId house, ev::Scope speaker) {
    if (speaker.kind != ev::ScopeKind::Character || !world.exists(sim::CharacterId(speaker.id))) {
        return {};
    }
    const auto person = sim::CharacterId(speaker.id);
    if (world.characters().dynasty[person.index()] != house) {
        return {};
    }
    return loc.format(world.dynasties().head[house.index()] == person ? "ui.event.role.head"
                                                                      : "ui.event.role.relative");
}

std::int32_t month_key(sim::Date date) noexcept {
    return date.year() * 12 + date.month() - 1;
}

ev::Urgency urgency_of(std::uint8_t code) noexcept {
    return code <= static_cast<std::uint8_t>(ev::Urgency::Critical)    ? ev::Urgency::Critical
           : code == static_cast<std::uint8_t>(ev::Urgency::Important) ? ev::Urgency::Important
                                                                       : ev::Urgency::Info;
}

}  // namespace

std::optional<EventView> build_event_view(const loc::Localizer& loc,
                                          const ev::TriggerEnv& env,
                                          const ev::Catalog& catalog,
                                          const ev::EventSet& set,
                                          const ev::Instance& instance,
                                          const EventOptionNames& names) {
    const auto* def = set.find(instance.event_key);
    if (def == nullptr || env.world == nullptr || instance.state != ev::InstanceState::Pending) {
        return std::nullopt;
    }
    const sim::World& world = *env.world;
    EventView out;
    out.instance = instance.instance;
    out.recipient = instance.recipient;
    out.urgency = def->urgency;
    out.priority = instance.priority;
    std::size_t default_position = 0;
    bool default_found = false;
    std::size_t first_available = 0;
    bool available_found = false;
    for (std::size_t i = 0; i < def->options.size() && out.option_map.size() < ui::EventWindow::kMaxOptions;
         ++i) {
        auto option = explain_option(loc, env, catalog, set, instance, i, names);
        if (!option) {
            continue;
        }
        const std::size_t position = out.window.options.size();
        if (option->available && !available_found) {
            available_found = true;
            first_available = position;
        }
        if (option->available && def->options[i].is_default && !default_found) {
            default_found = true;
            default_position = position;
        }
        out.window.options.push_back(std::move(*option));
        out.option_map.push_back(static_cast<std::uint8_t>(i));
    }
    if (out.window.options.empty()) {
        return std::nullopt;
    }
    out.window.default_option = default_found ? default_position : first_available;

    ev::Vm vm;
    const auto speaker = event_speaker(env, catalog, *def, instance, vm);
    const auto entity_args = event_text_args(*def, instance, names.entity, speaker);
    std::vector<Arg> args(names.text_args.begin(), names.text_args.end());
    args.insert(args.end(), entity_args.begin(), entity_args.end());

    auto& view = out.window;
    view.id = std::to_string(instance.instance);
    view.kind = std::string(kind_id(def->type));
    view.category = !def->category.empty() && loc.resolves("ui.event.category." + def->category)
                        ? def->category
                        : std::string{};
    view.title = loc.format(def->title_key, args);
    view.subtitle = optional_text(loc, def->subtitle_key, args);
    view.text = optional_text(loc, def->desc_key, args);
    view.quote = optional_text(loc, def->quote_key, args);
    view.portrait = def->image;
    const auto portrait_subject = speaker.empty() ? instance.scope : speaker;
    if (portrait_subject.kind == ev::ScopeKind::Character) {
        const auto file =
            CharacterPortraitIndex(world, names.campaign).file(sim::CharacterId(portrait_subject.id));
        if (!file.empty())
            view.portrait = file;
    }
    if (names.entity) {
        const auto who = speaker.empty() ? instance.scope : speaker;
        const auto entity = names.entity(who);
        const Arg name_args[] = {{"speaker", entity}};
        view.speaker = entity.name.empty() && entity.first.empty() && entity.fallback.empty()
                           ? std::string{}
                           : loc.format("ui.event.speaker", name_args);
        view.speaker_role = speaker_role(loc, world, instance.recipient, who);
    }
    view.date = format_date(loc, instance.fired_on);
    view.autopause = (instance.flags & ev::kInstanceAutopause) != 0;

    const auto used = std::min<std::int32_t>(instance.defer_count, set.settings.defer_max);
    out.defer_left = static_cast<std::uint8_t>(std::max<std::int32_t>(set.settings.defer_max - used, 0));
    return out;
}

std::optional<sim::Command> choose_command(const EventView& view, std::size_t position) {
    if (position >= view.window.options.size() || !view.window.options[position].available) {
        return std::nullopt;
    }
    return sim::Command{view.recipient,
                        sim::cmd::ChooseEventOption{view.instance, view.option_map[position]}};
}

std::optional<sim::Command> defer_command(const EventView& view) {
    if (view.defer_left == 0) {
        return std::nullopt;
    }
    return sim::Command{view.recipient, sim::cmd::DeferEvent{view.instance}};
}

NotificationListView build_notification_list(const loc::Localizer& loc,
                                             const sim::World& world,
                                             const ev::EventSet& set,
                                             sim::DynastyId recipient,
                                             const NotificationFilter& filter) {
    NotificationListView out;
    for (const auto& entry : ev::player_journal(world, recipient)) {
        if (!entry.read()) {
            ++out.unread;
            if (urgency_of(entry.urgency) == ev::Urgency::Critical) {
                ++out.unread_critical;
            }
        }
    }
    const auto rows =
        build_journal(loc, world, set, recipient, {filter.kind, filter.urgency, filter.unread_only});
    out.total = rows.size();
    out.rows.reserve(rows.size());
    for (const auto& row : rows) {
        out.rows.push_back({row.entry.seq,
                            row.entry.kind,
                            urgency_of(row.entry.urgency),
                            !row.entry.read(),
                            row.date,
                            row.text,
                            row.entry.key,
                            world.today() - row.entry.date});
    }
    std::ranges::stable_sort(out.rows, [](const NotificationRow& a, const NotificationRow& b) {
        return a.urgency != b.urgency ? a.urgency < b.urgency : a.seq > b.seq;
    });
    if (filter.limit != 0 && out.rows.size() > filter.limit) {
        out.rows.resize(filter.limit);
    }
    return out;
}

sim::Command acknowledge_command(sim::DynastyId recipient, std::uint32_t seq) {
    return sim::Command{recipient, sim::cmd::AcknowledgeJournal{seq}};
}

EventQueueView build_event_queue(const loc::Localizer& loc,
                                 const ev::TriggerEnv& env,
                                 const ev::Catalog& catalog,
                                 const ev::EventSet& set,
                                 sim::DynastyId recipient,
                                 const NotificationFilter& filter,
                                 const EventOptionNames& names) {
    EventQueueView out;
    if (env.world == nullptr || !sim::game::is_player(*env.world, recipient)) {
        return out;
    }
    const sim::World& world = *env.world;
    const auto& state = world.event_state();
    for (const auto id : ev::player_queue(world, recipient)) {
        const auto row = std::ranges::find(state.queue, id, &ev::Instance::instance);
        if (row == state.queue.end()) {
            continue;
        }
        if (auto view = build_event_view(loc, env, catalog, set, *row, names)) {
            out.modal.push_back(std::move(*view));
        }
    }
    for (const auto& row : state.queue) {
        if (row.recipient != recipient) {
            continue;
        }
        out.deferred += row.state == ev::InstanceState::Deferred ? 1U : 0U;
        out.chosen += row.state == ev::InstanceState::Chosen ? 1U : 0U;
    }
    out.modal_limit = static_cast<std::uint16_t>(
        std::clamp<std::int32_t>(set.settings.modal_per_month, 0, ev::kMaxModalCount));
    out.modal_this_month = state.meta.modal_month == month_key(world.today()) ? state.meta.modal_count : 0;
    out.autopause_pending = ev::autopause_pending(world);
    out.notifications = build_notification_list(loc, world, set, recipient, filter);
    return out;
}

}  // namespace pat::game
