// What happens to an event after its launch (E11-T12, docs/dev/event-engine.md sections 10.1...10.3, 10.5):
// the choice of the AI by `ai_chance`, the notifications and the queue of the player with its monthly limit,
// the resolution of an option (its effects, then `after`) and the answers of ChooseEventOption. Members of
// the Dispatcher (dispatch.hpp); the state is the queue, the meta record, the history and the journal of the
// World, nothing is kept here between passes.

#include "pat/core/assert.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/effects.hpp"
#include "pat/sim/events/option_preview.hpp"
#include "pat/sim/events/world_host.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim::events {

namespace {

/// The month of the counter of windows: year * 12 + (month - 1) (section 9.1).
[[nodiscard]] std::int32_t month_key(Date date) noexcept {
    return date.year() * 12 + date.month() - 1;
}

/// The meta record with the counter of windows of today's month (reset when the month changed).
[[nodiscard]] Meta month_meta(const World& world) {
    Meta meta = world.event_state().meta;
    const std::int32_t month = month_key(world.today());
    if (meta.modal_month != month) {
        meta.modal_month = month;
        meta.modal_count = 0;
    }
    return meta;
}

/// The monthly limit of windows (section 10.2). The crisis limit waits for the crisis phases of E12.
[[nodiscard]] std::uint16_t window_limit(const EventSettings& settings) noexcept {
    return static_cast<std::uint16_t>(std::clamp<std::int32_t>(settings.modal_per_month, 0, kMaxModalCount));
}

[[nodiscard]] std::uint8_t urgency_code(Urgency urgency) noexcept {
    return static_cast<std::uint8_t>(urgency);
}

/// The order of the queue (section 10.2): urgency (critical = 0 first), priority descending, then `tie`.
[[nodiscard]] bool queue_before(std::uint8_t urgency_a,
                                std::int32_t priority_a,
                                std::uint64_t tie_a,
                                std::uint8_t urgency_b,
                                std::int32_t priority_b,
                                std::uint64_t tie_b) noexcept {
    if (urgency_a != urgency_b) {
        return urgency_a < urgency_b;
    }
    if (priority_a != priority_b) {
        return priority_a > priority_b;
    }
    return tie_a < tie_b;
}

[[nodiscard]] std::int32_t scope_number(Scope scope) noexcept {
    return scope.empty() ? -1 : static_cast<std::int32_t>(scope.id);
}

[[nodiscard]] std::uint8_t option_decision_weight(const OpBuffer& effects) {
    for (std::size_t i = 0; i < effects.size(); ++i) {
        if (effects.entry(i).code == kEffRecordKeyDecision) {
            if (const auto weight = key_decision_weight(effects.args_of(i)); weight != 0) {
                return weight;
            }
        }
    }
    return 0;
}

}  // namespace

// ---- free functions -------------------------------------------------------------------------------------

std::uint8_t choose_by_ai_chance(const OptionChoice& choice, core::Pcg32& rng) {
    std::uint64_t total = 0;
    std::uint8_t first = kNoOption;
    for (std::uint8_t i = 0; i < choice.count && i < kMaxEventOptions; ++i) {
        if ((choice.avail_mask & (1U << i)) != 0) {
            total += choice.weight[i];
            if (first == kNoOption) {
                first = i;
            }
        }
    }
    if (first == kNoOption) {
        return kNoOption;
    }
    // one draw per decision, also when every weight is 0 (section 10.3)
    std::uint32_t pick = rng.bounded(total > 0 ? static_cast<std::uint32_t>(total) : 1U);
    if (total == 0) {
        return first;
    }
    for (std::uint8_t i = 0; i < choice.count && i < kMaxEventOptions; ++i) {
        if ((choice.avail_mask & (1U << i)) == 0) {
            continue;
        }
        if (pick < choice.weight[i]) {
            return i;
        }
        pick -= choice.weight[i];
    }
    return first;  // not reached: the draw is below the total
}

std::vector<InstanceId> player_queue(const World& world, DynastyId recipient) {
    std::vector<const Instance*> rows;
    for (const Instance& row : world.event_state().queue) {
        if (row.recipient == recipient && row.state == InstanceState::Pending) {
            rows.push_back(&row);
        }
    }
    std::ranges::sort(rows, [](const Instance* a, const Instance* b) {
        return queue_before(a->urgency, a->priority, a->instance, b->urgency, b->priority, b->instance);
    });
    std::vector<InstanceId> out;
    out.reserve(rows.size());
    for (const Instance* row : rows) {
        out.push_back(row->instance);
    }
    return out;
}

std::vector<JournalEntry>
player_journal(const World& world, DynastyId recipient, const JournalFilter& filter) {
    const State& state = world.event_state();
    std::vector<JournalEntry> rows;
    if (!game::is_player(world, recipient)) {
        return rows;
    }
    for (const JournalEntry& row : state.journal) {
        if (row.recipient == recipient && (!filter.kind || row.kind == *filter.kind) &&
            (!filter.urgency || row.urgency == urgency_code(*filter.urgency)) &&
            (!filter.unread_only || !row.read())) {
            rows.push_back(row);
        }
    }
    return rows;
}

bool autopause_pending(const World& world) noexcept {
    const State& state = world.event_state();
    return std::ranges::any_of(state.queue,
                               [&](const Instance& row) {
                                   return row.state == InstanceState::Pending &&
                                          (row.flags & kInstanceAutopause) != 0 &&
                                          game::is_player(world, row.recipient);
                               }) ||
           std::ranges::any_of(state.journal, [&](const JournalEntry& row) {
               return row.urgency == urgency_code(Urgency::Critical) && row.kind != JournalKind::Rumor &&
                      !row.read() && game::is_player(world, row.recipient);
           });
}

// ---- runs and commits -----------------------------------------------------------------------------------

RunResult Dispatcher::run_effect(
    World& world, const EventDef& def, const Program& program, Scope scope, const SavedSlots& saved) {
    const EventSettings& settings = set_->settings;
    const TriggerEnv env = config_.trigger_env(world);
    WorldVmHost host(world, catalog_, env);
    host.set_rng(&world.rng().stream("events.run", def.key));
    RunOptions options;
    options.kind = Kind::Effect;
    options.root = scope;
    options.saved = saved;
    options.max_instr = settings.max_effect_instr;
    options.max_commands = settings.max_commands;
    options.max_state_ops = settings.max_state_ops;
    RunResult r = vm_.run(program, host, options);
    ++stats_.vm_runs;
    stats_.wu += r.wu;
    if (!r.ok) {
        ++stats_.vm_aborts;
    }
    return r;
}

void Dispatcher::commit(World& world,
                        const EventDef& def,
                        const RunResult& r,
                        std::uint8_t depth,
                        std::uint8_t tick_depth,
                        bool player_choice) {
    // the state operations at once (the next run sees them, section 7.6), the commands for the next tick
    // boundary, the immediate starts for this pass (section 11.1)
    StateOpContext context;
    context.world = &world;
    context.set = set_.get();
    context.event = &def;
    context.depth = depth;
    context.saved = r.saved;
    StateOpReport report;
    apply_state_ops(context, r.state_ops, report);
    if (report.state_full) {
        state_full_ = true;
    }
    EffectEnv effects;
    effects.triggers = config_.trigger_env(world);
    effects.historical_anchor = def.anchor;
    effects.player_choice = player_choice;
    effects.rng = &world.rng().stream("events.run", def.key);
    (void)effects_to_commands(effects, r.commands, commands_);
    for (const ChainStart& start : report.chained) {
        PendingChain pending;
        pending.start = start;
        pending.depth = static_cast<std::uint8_t>(std::min(depth + 1, 255));
        pending.tick_depth = static_cast<std::uint8_t>(std::min(tick_depth + 1, 255));
        pending.saved_count = pack_saved(def, r.saved, pending.saved);
        chain_queue_.push_back(pending);
    }
}

void Dispatcher::record_abort(
    World& world, const EventDef& def, Scope scope, std::uint16_t reason, std::uint8_t option) {
    const EventSettings& settings = set_->settings;
    const Date today = world.today();
    HistoryEntry history;
    history.date = today;
    history.event_key = def.key;
    history.outcome = HistoryOutcome::Aborted;
    history.scope = scope;
    history.option = option;
    history.detail = reason;
    if (!world.append_event_history(history)) {
        state_full_ = true;
    }
    // the event rests on this scope (section 11.2)
    const std::int64_t rest = std::int64_t{settings.abort_disable_months} * settings.pulse_month_days;
    if (rest > 0 && !world.set_event_cooldown(Cooldown{
                        scope, def.key, today + static_cast<std::int32_t>(std::min(rest, kMaxStateDays))})) {
        state_full_ = true;
    }
}

void Dispatcher::cancel(World& world, const EventDef& def, Scope scope) {
    ++stats_.cancelled;
    HistoryEntry history;
    history.date = world.today();
    history.event_key = def.key;
    history.outcome = HistoryOutcome::Cancelled;
    history.scope = scope;
    if (!world.append_event_history(history)) {
        state_full_ = true;
    }
}

// ---- options --------------------------------------------------------------------------------------------

OptionChoice Dispatcher::evaluate_options(
    World& world, const EventDef& def, Scope scope, const SavedSlots& saved, bool weights) {
    OptionChoice choice;
    choice.count = static_cast<std::uint8_t>(std::min(def.options.size(), kMaxEventOptions));
    if (choice.count == 0) {
        return choice;
    }
    const TriggerEnv env = config_.trigger_env(world);
    WorldVmHost host(world, catalog_, env);
    host.set_rng(&world.rng().stream("events.run", def.key));
    const auto run = [&](const Program& program, Kind kind) {
        RunOptions options;
        options.kind = kind;
        options.root = scope;
        options.saved = saved;
        options.max_instr = set_->settings.max_trigger_instr;
        RunResult r = vm_.run(program, host, options);
        ++stats_.vm_runs;
        stats_.wu += r.wu;
        return r;
    };
    for (std::uint8_t i = 0; i < choice.count; ++i) {
        const OptionDef& option = def.options[i];
        const bool shown = !option.visible || run(*option.visible, Kind::Trigger).truthy();
        if (!shown || (option.available && !run(*option.available, Kind::Trigger).truthy())) {
            continue;
        }
        if (option.effect &&
            option_payment_shortfall(env, set_->settings, vm_, host, *option.effect, scope, saved) > 0) {
            continue;
        }
        choice.avail_mask = static_cast<std::uint8_t>(choice.avail_mask | (1U << i));
        if (!weights) {
            continue;
        }
        if (option.ai_chance) {
            // weight = max(0, ai_chance): the accumulator in Run, without a breakdown (section 10.3)
            const RunResult r = run(*option.ai_chance, Kind::Value);
            choice.weight[i] = r.ok && r.has_value ? option_weight(r.fixed()) : 0;
        } else {
            choice.weight[i] = kDefaultOptionWeight;
        }
    }
    return choice;
}

std::uint8_t Dispatcher::ai_choose(
    World& world, const EventDef& def, Scope scope, DynastyId recipient, const OptionChoice& choice) {
    if (choice.avail_mask == 0) {
        return kNoOption;
    }
    ++stats_.ai_choices;
    core::Pcg32& rng = world.rng().stream("events.ai", def.key);
    const auto& chooser = config_.chooser ? config_.chooser : dynasty_chooser_;
    if (chooser) {
        const auto picked = chooser(world, def, scope, recipient, choice, rng);
        if (picked.option < choice.count && (choice.avail_mask & (1U << picked.option)) != 0) {
            if (picked.log) {
                (void)world.append_ai_log(*picked.log);
            }
            return picked.option;
        }
    }
    return choose_by_ai_chance(choice, rng);
}

std::uint8_t Dispatcher::ai_resolve(
    World& world, const EventDef& def, const Launch& launch, DynastyId recipient, HistoryOutcome outcome) {
    const OptionChoice choice = evaluate_options(world, def, launch.scope, launch.saved, true);
    const std::uint8_t option = ai_choose(world, def, launch.scope, recipient, choice);
    if (option == kNoOption) {
        cancel(world, def, launch.scope);  // no option is available: the event does not happen
        return kNoOption;
    }
    Resolution resolution;
    resolution.scope = launch.scope;
    resolution.saved = launch.saved;
    resolution.depth = launch.depth;
    resolution.tick_depth = launch.tick_depth;
    resolution.option = option;
    resolution.outcome = outcome;
    resolve(world, def, resolution);
    return option;
}

void Dispatcher::resolve(World& world, const EventDef& def, const Resolution& resolution) {
    ++stats_.resolved;
    SavedSlots saved = resolution.saved;
    DecisionMarker decision;
    // the effects of the option, then `after`: each run is committed like `immediate`, so `after` sees
    // what the option did (section 7.6); a rolled-back run stops the resolution (the history says which)
    if (resolution.option < def.options.size() && def.options[resolution.option].effect) {
        const RunResult r =
            run_effect(world, def, *def.options[resolution.option].effect, resolution.scope, saved);
        if (!r.ok) {
            record_abort(
                world, def, resolution.scope, static_cast<std::uint16_t>(r.reason), resolution.option);
            return;
        }
        saved = r.saved;
        const std::size_t command_begin = commands_.size();
        commit(world, def, r, resolution.depth, resolution.tick_depth, resolution.player_choice.has_value());
        if (resolution.player_choice) {
            decision.weight = option_decision_weight(r.commands);
            if (decision.weight != 0) {
                for (const Command& command : std::span(commands_).subspan(command_begin)) {
                    if (const auto* chronicle = std::get_if<cmd::RecordChronicle>(&command.payload)) {
                        if (!game::is_player(world, chronicle->dynasty))
                            continue;
                        decision.subject = chronicle->a;
                        decision.second = chronicle->b;
                        decision.chronicle_param = chronicle->param;
                        break;
                    }
                }
            }
        }
    }
    if (def.after) {
        const RunResult r = run_effect(world, def, *def.after, resolution.scope, saved);
        if (!r.ok) {
            record_abort(
                world, def, resolution.scope, static_cast<std::uint16_t>(r.reason), resolution.option);
            return;
        }
        commit(world, def, r, resolution.depth, resolution.tick_depth);
    }
    if (resolution.player_choice && decision.weight != 0) {
        decision.instance = *resolution.player_choice;
        decision.event = def.key;
        decision.option = resolution.option;
        key_decisions_.push_back(decision);
    }
    HistoryEntry history;
    history.date = world.today();
    history.event_key = def.key;
    history.outcome = resolution.outcome;
    history.scope = resolution.scope;
    history.option = resolution.option;
    if (!world.append_event_history(history)) {
        state_full_ = true;
    }
}

void Dispatcher::journal(World& world,
                         const EventDef& def,
                         Scope scope,
                         DynastyId recipient,
                         JournalKind kind,
                         std::uint8_t option) {
    const Date today = world.today();
    JournalEntry entry;
    entry.date = today;
    entry.recipient = recipient;
    entry.kind = kind;
    entry.urgency = urgency_code(def.urgency);
    entry.key = def.group_key.empty() ? def.key : event_key(def.group_key);
    entry.a = scope_number(scope);
    entry.b = option == kNoOption ? -1 : option;
    entry.param = 1;  // how many notifications the row stands for
    if (!def.group_key.empty()) {
        // section 10.2: the notifications of one group, recipient and day are one row with a count
        const std::vector<JournalEntry>& rows = world.event_state().journal;
        for (auto it = rows.rbegin(); it != rows.rend() && it->date == today; ++it) {
            if (it->recipient == recipient && it->kind == kind && it->key == entry.key && !it->read()) {
                JournalEntry merged = *it;
                merged.a = merged.a == entry.a ? merged.a : -1;
                merged.b = merged.b == entry.b ? merged.b : -1;
                merged.param = merged.param + 1;
                merged.urgency = std::min(merged.urgency, entry.urgency);
                (void)world.update_event_journal(merged);
                return;
            }
        }
    }
    (void)world.append_event_journal(entry);
}

// ---- routing and the queue ------------------------------------------------------------------------------

void Dispatcher::route(World& world, const EventDef& def, const Launch& launch) {
    Resolution resolution;
    resolution.scope = launch.scope;
    resolution.saved = launch.saved;
    resolution.depth = launch.depth;
    resolution.tick_depth = launch.tick_depth;
    if (def.options.empty()) {
        resolve(world, def, resolution);  // nothing to choose: `after` and the history
        return;
    }
    // the recipients (section 10.3): the house of the scope; for the realm, the player (GameSetup, E30-T03)
    std::array<DynastyId, kMaxPlayers> players{};
    std::size_t count = 0;
    DynastyId house;
    if (launch.scope.kind == ScopeKind::Realm) {
        if (const DynastyId player = game::player_dynasty(world); player.valid()) {
            players[count++] = player;
        }
    } else {
        house = recipient_of(world, launch.scope);
        if (house.valid() && game::is_player(world, house)) {
            players[count++] = house;
        }
    }
    // hidden and silent events are never shown (section 10.1); the AI decides for its own houses
    const bool shown = def.type != EventType::Hidden && def.display != Display::Silent;
    if (!shown || count == 0) {
        (void)ai_resolve(world, def, launch, house, HistoryOutcome::Fired);
        return;
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (def.display == Display::Notification) {
            // the default option at once, and a row of the journal (section 10.1)
            const OptionChoice choice = evaluate_options(world, def, launch.scope, launch.saved, false);
            std::uint8_t option = kNoOption;
            for (std::uint8_t k = 0; k < choice.count; ++k) {
                if ((choice.avail_mask & (1U << k)) != 0 &&
                    (option == kNoOption || (def.options[k].is_default && !def.options[option].is_default))) {
                    option = k;
                }
            }
            if (option == kNoOption) {
                cancel(world, def, launch.scope);
                continue;
            }
            resolution.option = option;
            resolve(world, def, resolution);
            journal(world, def, launch.scope, players[i], JournalKind::Notify, option);
        } else {
            presentations_.push_back(Presentation{launch, players[i], presentation_seq_++});
        }
    }
}

void Dispatcher::present(World& world) {
    const EventSet& set = *set_;
    const Date today = world.today();
    const std::uint16_t limit = window_limit(set.settings);
    while (!presentations_.empty()) {
        std::vector<Presentation> batch = std::move(presentations_);
        presentations_.clear();
        std::ranges::sort(batch, [&](const Presentation& a, const Presentation& b) {
            const EventDef& x = set.events[a.launch.event];
            const EventDef& y = set.events[b.launch.event];
            return queue_before(
                urgency_code(x.urgency), x.priority, a.order, urgency_code(y.urgency), y.priority, b.order);
        });
        for (const Presentation& p : batch) {
            const EventDef& def = set.events[p.launch.event];
            const OptionChoice choice = evaluate_options(world, def, p.launch.scope, p.launch.saved, false);
            if (choice.avail_mask == 0) {
                cancel(world, def, p.launch.scope);
                continue;
            }
            Instance row;
            row.event_key = def.key;
            row.recipient = p.recipient;
            row.scope = p.launch.scope;
            row.fired_on = today;
            row.avail_mask = choice.avail_mask;
            row.urgency = urgency_code(def.urgency);
            row.priority = static_cast<std::uint8_t>(std::clamp<std::int32_t>(def.priority, 0, 100));
            row.flags = def.autopause != AutoPause::Never ? kInstanceAutopause : 0;
            row.depth = p.launch.depth;
            row.saved_count = pack_saved(def, p.launch.saved, row.saved);

            // the monthly limit (section 10.2): critical windows are not counted
            const bool free = def.urgency == Urgency::Critical;
            const bool fits = free || month_meta(world).modal_count < limit;
            if (fits && !free) {
                row.flags = static_cast<std::uint8_t>(row.flags | kInstanceCounted);
            } else if (!fits && !def.demotable) {
                row.state = InstanceState::Deferred;  // waits for a window of the next month
                row.defer_until = today.first_of_next_month();
            }
            if (fits || !def.demotable) {
                if (world.enqueue_event_instance(row)) {
                    ++stats_.queued;
                    if (fits && !free) {
                        // read after the enqueue: it moved next_instance_id, and the meta record only grows
                        Meta meta = month_meta(world);
                        ++meta.modal_count;
                        const bool counted = world.set_event_meta(meta);
                        PAT_ASSERT(counted, "the counter of windows must be writable");
                        (void)counted;
                    }
                    continue;
                }
                // the queue is full: a new window is demoted like an excess one (section 10.2)
            }
            ++stats_.demoted;
            const std::uint8_t option =
                ai_resolve(world, def, p.launch, p.recipient, HistoryOutcome::Demoted);
            if (option != kNoOption) {
                journal(world, def, p.launch.scope, p.recipient, JournalKind::Demoted, option);
            }
        }
        drain_chains(world);  // a demoted event may start others, which may ask for windows again
    }
}

// ---- stage -1: the answers and the deferred ----------------------------------------------------------

void Dispatcher::bring_back(World& world, const Instance row) {  // a copy: the row may leave the table
    const EventDef* def = set_->find(row.event_key);
    if (def == nullptr) {
        (void)world.remove_event_instance(row.instance);  // reconcile() removes these on load
        return;
    }
    const SavedSlots saved = unpack_saved(*def, row.saved, row.saved_count);
    const OptionChoice choice = evaluate_options(world, *def, row.scope, saved, false);
    if (choice.avail_mask == 0) {
        (void)world.remove_event_instance(row.instance);
        cancel(world, *def, row.scope);
        return;
    }
    Instance back = row;
    back.state = InstanceState::Pending;
    back.defer_until = kNoDate;
    back.avail_mask = choice.avail_mask;
    const bool free = row.urgency == urgency_code(Urgency::Critical);
    if ((row.flags & kInstanceCounted) == 0 && !free) {
        // deferred by the limit: it takes a window of its new month, or waits for the next one
        Meta meta = month_meta(world);
        if (meta.modal_count >= window_limit(set_->settings)) {
            back.state = InstanceState::Deferred;
            back.defer_until = world.today().first_of_next_month();
        } else {
            ++meta.modal_count;
            (void)world.set_event_meta(meta);
            back.flags = static_cast<std::uint8_t>(back.flags | kInstanceCounted);
        }
    }
    (void)world.update_event_instance(back);
}

void Dispatcher::resolve_chosen(World& world) {
    if (world.event_state().queue.empty()) {
        return;
    }
    const Date today = world.today();
    std::vector<InstanceId> chosen;
    std::vector<InstanceId> due;
    for (const Instance& row : world.event_state().queue) {
        if (row.state == InstanceState::Chosen) {
            chosen.push_back(row.instance);
        } else if (row.state == InstanceState::Deferred && row.defer_until <= today) {
            due.push_back(row.instance);
        }
    }
    for (const InstanceId id : chosen) {
        const Instance* found = world.find_event_instance(id);
        if (found == nullptr || found->state != InstanceState::Chosen) {
            continue;
        }
        const Instance row = *found;
        const EventDef* def = set_->find(row.event_key);
        if (def == nullptr) {
            (void)world.remove_event_instance(id);
            continue;
        }
        const SavedSlots saved = unpack_saved(*def, row.saved, row.saved_count);
        // the conditions of the option are checked again at the moment of the choice (EVT-A5)
        const OptionChoice choice = evaluate_options(world, *def, row.scope, saved, false);
        if (row.option >= choice.count || (choice.avail_mask & (1U << row.option)) == 0) {
            if (choice.avail_mask == 0) {
                (void)world.remove_event_instance(id);
                cancel(world, *def, row.scope);
                continue;
            }
            Instance again = row;  // the window is shown again with what is available now
            again.state = InstanceState::Pending;
            again.option = kNoOption;
            again.avail_mask = choice.avail_mask;
            (void)world.update_event_instance(again);
            continue;
        }
        // the row goes first: the choice is applied exactly once (section 10.1)
        (void)world.remove_event_instance(id);
        Resolution resolution;
        resolution.scope = row.scope;
        resolution.saved = saved;
        resolution.depth = row.depth;
        resolution.option = row.option;
        if (game::is_player(world, row.recipient) && def->type != EventType::Hidden &&
            def->display == Display::Modal) {
            resolution.player_choice = row.instance;
        }
        resolve(world, *def, resolution);
        drain_chains(world);
    }
    for (const InstanceId id : due) {
        const Instance* found = world.find_event_instance(id);
        if (found != nullptr && found->state == InstanceState::Deferred) {
            bring_back(world, *found);
        }
    }
    present(world);  // windows asked for by the starts of the resolved options
}

}  // namespace pat::sim::events
