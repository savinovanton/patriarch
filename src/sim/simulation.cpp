#include "pat/sim/simulation.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/profile.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/crisis/denunciation.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/reconcile.hpp"
#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/key_decisions.hpp"
#include "pat/sim/religion/faith_policy.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_disputes.hpp"
#include "pat/sim/succession_regency.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

#include "army/movement.hpp"
#include "permille_bucket.hpp"

namespace pat::sim {

namespace {
void bind_session_rules(World& world, const SimulationConfig& config) {
    world.set_economy_hooks(config.economy_hooks);
    world.set_crisis_rules_hash(config.crisis_rules ? config.crisis_rules->hash() : 0);
    world.set_army_rules_hash(config.army_rules ? config.army_rules->hash() : 0);
    if (config.relations_rules)
        world.set_cooperation_rules(*config.relations_rules);
    else
        world.set_cooperation_rules({});
}

struct InternalCommands {
    World& world;
    const CommandContent& content;
    CommandLog& log;
    CommandChanges& changes;
    ApplyStats& stats;

    void apply(std::span<const Command> commands, std::vector<DepartedHead>* departures = nullptr) const {
        if (commands.empty()) {
            return;
        }
        const auto result = process_commands(
            world, commands, CommandSource::Internal, log, content, departures, nullptr, &changes);
        stats.applied += result.applied;
        stats.rejected += result.rejected;
    }

    void end_due_regencies() const {
        if (content.succession == nullptr) {
            return;
        }
        std::vector<Command> dismissals;
        for (const auto& row : world.family().regencies) {
            if (const auto reason = regency_end_due(world, row)) {
                dismissals.push_back({{}, cmd::DismissRegent{row.dynasty, *reason, row.ward}});
            }
        }
        apply(dismissals);
    }

    void apply_opening(std::span<const Command> pending, std::vector<DepartedHead>* departures) const {
        // The last excluded day is until - 1. Remove the trait before testing today's petitions and grants.
        if (content.court != nullptr && !world.court().disgraces.empty())
            apply(due_disgrace_releases(world));
        // A ward comes of age on this date, before the queued commands can use a regent's authority.
        end_due_regencies();
        const auto opening = log.size();
        apply(pending, departures);
        if (content.army_routes && world.army_enabled() && log.size() > opening) {
            // Derive the next leg from the orders actually in force after all simultaneous
            // arrivals. This boundary is shared by order_snapshot and the live simulation.
            apply(army::movement::arrival_departures(world, content, log.entries().subspan(opening)));
        }
        if (!content.crisis || !world.crisis().realm.enabled || world.crisis().denunciations.empty())
            return;
        // Resolution erases the row and can expose a plot. Resolve in filing order against the
        // live state, including preceding verdicts. The order preview runs this same code on a copy.
        std::array<crisis::DenunciationId, crisis::kMaxDenunciations> due{};
        std::size_t count = 0;
        for (const auto& row : world.crisis().denunciations)
            if (crisis::investigation_due(world, row))
                due[count++] = row.id;
        for (std::size_t i = 0; i < count; ++i) {
            const auto* row = world.find_crisis_denunciation(due[i]);
            if (!row)
                continue;
            const auto roll =
                static_cast<std::uint16_t>(permille_bucket(world.rng().stream("crisis.plot", 0).next_u32()));
            const Command order{{}, crisis::resolve_report(world, *row, content, roll)};
            apply({&order, 1}, departures);
        }
    }
};
}  // namespace

Simulation::Simulation(World world, SimulationConfig config)
    : world_(std::move(world)), config_(config), executor_(std::make_unique<SerialExecutor>()),
      external_(std::make_unique<core::SpscQueue<Command>>(config.external_queue_capacity)),
      scratch_(config.scratch_block_bytes) {
    bind_session_rules(world_, config_);
}

void Simulation::set_crisis_content(std::shared_ptr<const crisis::CrisisRules> rules) {
    config_.crisis_rules = std::move(rules);
    bind_session_rules(world_, config_);
}

void Simulation::set_relations_content(std::shared_ptr<const RelationsRules> rules) {
    config_.relations_rules = std::move(rules);
    bind_session_rules(world_, config_);
}

void Simulation::add_system(std::unique_ptr<System> system) {
    PAT_ASSERT(system != nullptr, "add_system(nullptr)");
    PAT_ASSERT(tick_count() == 0, "systems must be registered before the first tick");
    for (const auto& existing : systems_) {
        PAT_ASSERT(existing->name() != system->name(), "duplicate system name: {}", system->name());
    }
    systems_.push_back(std::move(system));
    disable_telemetry();  // Registration changes the observer's metric layout, never game state.
}

core::Result<void> Simulation::enable_telemetry(std::size_t window) {
    using R = core::Result<void>;
    if (telemetry_ && telemetry_->active())
        return R::err({1, "enable telemetry between ticks"});
    auto created = core::Telemetry::create(window, std::max<std::size_t>(64, systems_.size() + 7));
    if (!created)
        return R::err(created.error());
    auto next = std::move(created).value();
    TelemetryMetrics ids;
    std::array<core::MetricId*, 7> targets{
        &ids.tick, &ids.weekly, &ids.monthly, &ids.quarterly, &ids.yearly, &ids.internal, &ids.external};
    constexpr std::array<std::string_view, 7> names{"sim.tick",
                                                    "sim.tick.weekly",
                                                    "sim.tick.monthly",
                                                    "sim.tick.quarterly",
                                                    "sim.tick.yearly",
                                                    "sim.commands.internal",
                                                    "sim.commands.external"};
    for (std::size_t i = 0; i < names.size(); ++i) {
        auto registered = next->register_metric(names[i]);
        if (!registered)
            return R::err(registered.error());
        *targets[i] = registered.value();
    }
    std::vector<core::MetricId> system_ids;
    for (const auto& system : systems_) {
        auto registered = next->register_metric("system." + std::string(system->name()));
        if (!registered)
            return R::err(registered.error());
        system_ids.push_back(registered.value());
    }
    telemetry_ = std::move(next);
    telemetry_metrics_ = ids;
    system_metrics_ = std::move(system_ids);
    return R::ok();
}

void Simulation::disable_telemetry() {
    if (telemetry_ && telemetry_->active())
        return;
    telemetry_.reset();
    system_metrics_.clear();
}

std::shared_ptr<const core::TelemetrySnapshot> Simulation::telemetry_snapshot() const {
    return telemetry_ ? std::make_shared<const core::TelemetrySnapshot>(telemetry_->snapshot()) : nullptr;
}

void Simulation::set_executor(std::unique_ptr<TaskExecutor> executor) {
    PAT_ASSERT(executor != nullptr, "set_executor(nullptr)");
    executor_ = std::move(executor);
}

void Simulation::set_ai_rules(std::shared_ptr<const ai::AiRules> rules) {
    config_.ai_rules = std::move(rules);
    if (event_dispatcher_)
        event_dispatcher_->set_ai_rules(config_.ai_rules);
}

void Simulation::set_event_dispatcher(std::shared_ptr<const events::EventSet> set,
                                      std::shared_ptr<events::Dispatcher> dispatcher) {
    PAT_ASSERT(tick_count() == 0, "install the event dispatcher before the first tick");
    config_.event_settings = std::shared_ptr<const events::EventSettings>(set, &set->settings);
    event_set_ = std::move(set);
    event_dispatcher_ = std::move(dispatcher);
    if (event_dispatcher_)
        event_dispatcher_->set_ai_rules(config_.ai_rules);
}

bool Simulation::reload_events(std::shared_ptr<const events::EventSet> set) {
    if (!developer_mode_ || !event_dispatcher_ || !set) {
        return false;
    }
    const bool rules_changed = event_set_->hash() != set->hash();
    event_dispatcher_->replace_set(set);
    config_.event_settings = std::shared_ptr<const events::EventSettings>(set, &set->settings);
    event_set_ = std::move(set);
    if (rules_changed) {
        events::reconcile(world_, *event_set_);
        const Command marker{kDeveloperActor, cmd::EventSetReloaded{event_set_->hash()}};
        log_.append({world_.today(), CommandSource::Internal, Rejection::None, marker});
    }
    return true;
}

void Simulation::restore_state(World world, std::vector<Command> pending_internal) {
    world_ = std::move(world);
    bind_session_rules(world_, config_);
    // A loaded or copied world has exactly-sized columns; leave room so the first births after a
    // load do not reallocate every character column (E2 benchmark sim.telemetry_tick, #217).
    const std::size_t characters = world_.characters().ids.capacity();
    world_.reserve_character_headroom(characters / 8 + 64);
    pending_internal_ = std::move(pending_internal);
    log_.clear();
    if (event_set_) {
        events::reconcile(world_, *event_set_);
    }
    for (const auto& system : systems_) {
        system->on_state_restored(world_);
    }
    report_ = TickReport{};
    if (telemetry_)
        telemetry_->clear();
}

CommandContent Simulation::installed_rules() const noexcept {
    return {.traits = config_.traits.get(),
            .economy = config_.economy_rules.get(),
            .marriage = config_.marriage_rules.get(),
            .succession = config_.succession_rules.get(),
            .court = config_.court_rules.get(),
            .emperor = config_.emperor_source.get(),
            .servant_names = config_.servant_names.get(),
            .relations = config_.relations_rules.get(),
            .army = config_.army_rules.get(),
            .army_routes = config_.army_routes.get(),
            .crisis = config_.crisis_rules.get(),
            .ai = config_.ai_rules.get(),
            .influence = config_.influence_rules.get(),
            .founding = config_.founding_rules.get(),
            .religion = config_.religion_rules.get()};
}

CommandContent Simulation::day_rules(const FaithPolicy* faith, std::int64_t tick) const noexcept {
    auto content = installed_rules();
    content.faith = faith;
    content.events = config_.event_settings.get();
    content.event_set = event_set_.get();
    content.developer_mode = developer_mode_;
    content.start_boundary = tick == 1;
    content.game_rules = config_.game_rules.get();
    content.goals_enabled = config_.goals_enabled;
    return content;
}

Date Simulation::next_tick_date() const noexcept {
    return world_.calendar().next_tick_date(config_.process_start_date);
}

std::shared_ptr<const World> Simulation::order_snapshot() const {
    auto next = std::make_shared<World>(world_);
    (void)next->advance_day(config_.process_start_date);
    const religion::ChurchFaithPolicy church(*next);
    const auto content =
        day_rules(church.active_or(config_.faith_policy.get()), next->calendar().tick_count());
    CommandLog log;
    CommandChanges changes{};
    ApplyStats stats{};
    std::vector<DepartedHead> departures;
    const InternalCommands orders{*next, content, log, changes, stats};
    orders.apply_opening(pending_internal_, next->dynasty_mode() ? &departures : nullptr);
    return next;
}

const TickReport& Simulation::tick() {
    PAT_PROFILE_SCOPE("sim.tick");
    core::TelemetryFrame telemetry_frame(telemetry_.get(), tick_count() + 1);
    core::ScopedTimer tick_timer(telemetry_.get(), telemetry_metrics_.tick);

    // 1. calendar
    report_.events = world_.advance_day(config_.process_start_date);
    report_.date = world_.today();
    report_.tick_index = world_.calendar().tick_count();
    if (report_.events.new_week)
        tick_timer.include(telemetry_metrics_.weekly);
    if (report_.events.new_month)
        tick_timer.include(telemetry_metrics_.monthly);
    if (report_.events.new_quarter)
        tick_timer.include(telemetry_metrics_.quarterly);
    if (report_.events.new_year)
        tick_timer.include(telemetry_metrics_.yearly);

    // Fresh per-tick resources.
    scratch_.reset();
    budget_.reset(config_.wu_per_tick);
    std::vector<DepartedHead> departed_heads;
    auto* vacancies = world_.dynasty_mode() ? &departed_heads : nullptr;
    // A snapshot-bound adapter stays local even if Simulation moves between sessions.
    const religion::ChurchFaithPolicy church(world_);
    const auto content = day_rules(church.active_or(config_.faith_policy.get()), report_.tick_index);

    // 2. commands emitted by systems during the previous tick
    const std::size_t log_begin = log_.size();
    CommandChanges command_changes{log_begin};
    report_.internal_commands = {};
    const InternalCommands orders{world_, content, log_, command_changes, report_.internal_commands};
    {
        PAT_SCOPED_TIMER(telemetry_.get(), telemetry_metrics_.internal, "sim.commands.internal");
        std::span<const Command> pending;
        if (!pending_internal_.empty()) {
            batch_ = std::move(pending_internal_);
            pending_internal_.clear();
            pending = batch_;
        }
        orders.apply_opening(pending, vacancies);
    }

    // 3. commands submitted from outside (bounded by what is queued right now, so a fast producer
    //    cannot stall the tick)
    {
        PAT_SCOPED_TIMER(telemetry_.get(), telemetry_metrics_.external, "sim.commands.external");
        batch_.clear();
        std::size_t remaining = external_->size_approx();
        // Keep the timing scope and reset the report even on days without input.
        if (remaining == 0) {
            report_.external_commands = {};
        } else {
            Command command;
            while (remaining > 0 && external_->try_pop(command)) {
                batch_.push_back(command);
                --remaining;
            }
            report_.external_commands = process_commands(world_,
                                                         batch_,
                                                         CommandSource::External,
                                                         log_,
                                                         content,
                                                         vacancies,
                                                         &report_.internal_commands,
                                                         &command_changes);
        }
    }

    // Resolve against the final membership, after deaths and explicit appointments in both batches.
    for (const auto& departure : departed_heads) {
        const auto dynasty = departure.dynasty;
        const auto predecessor = departure.predecessor;
        if (world_.dynasties().head[dynasty.index()].valid() || world_.family_dispute(dynasty) != nullptr) {
            continue;
        }
        if (config_.succession_policy) {
            const auto command = succession_step(
                world_, dynasty, config_.succession_policy->resolve(world_, dynasty, predecessor));
            if (command) {
                orders.apply({&*command, 1}, vacancies);
            }
            continue;
        }
        const CharacterId successor = fallback_successor(world_, dynasty, predecessor);
        if (successor.valid()) {
            const Command appointment{{}, cmd::SetDynastyHead{dynasty, successor}};
            orders.apply({&appointment, 1});
        }
    }

    // Deaths can remove or change a dispute caretaker, or invalidate an unrelated dynasty's regent.
    if (content.succession != nullptr) {
        orders.end_due_regencies();
        for (const auto& dispute : world_.family().disputes) {
            if (const auto appointment = choose_regent(world_, *content.succession, dispute.dynasty)) {
                const Command command{{}, *appointment};
                orders.apply({&command, 1});
            }
        }
    }

    // court.holders checks the final state of the command boundary before the economy and event systems.
    if (content.court != nullptr) {
        orders.apply(due_office_releases(world_, *content.court));
        orders.apply(due_servant_releases(world_, *content.court));
        const auto retired = due_court_retirements(world_, *content.court);
        orders.apply(retired.withdrawals);
        for (const auto seat : retired.closed)
            PAT_VERIFY(world_.remove_court_vacancy(seat));
        // court.vacancy runs after releases and before the economy. Preserve vacancy ID order while
        // applying each decision to the current world: earlier appointments change later eligibility.
        if (world_.dynasty_mode()) {
            const auto emperor = court_emperor(world_, content.emperor);
            if (emperor.valid()) {
                std::vector<court::VacancyId> due;
                for (const auto& seat : world_.court().vacancies)
                    if (seat.decide_by <= world_.today())
                        due.push_back(seat.id);
                for (const auto id : due) {
                    const auto* seat = world_.find_court_vacancy(id);
                    if (seat != nullptr) {
                        if (auto decision = court::appointment_decision(
                                world_, *content.court, *seat, emperor, content.traits)) {
                            const Command command{{}, std::move(*decision)};
                            orders.apply({&command, 1});
                        }
                    }
                }
            }
            if (world_.today().ymd().day == 2)
                orders.apply(new_court_vacancies(world_, *content.court, config_.court_region));
        }
    }

    if (content.crisis && !world_.crisis().plots.empty()) {
        orders.apply(crisis::due_plot_departures(world_, content));
    }

    // 4. systems
    report_.systems.clear();
    TickContext context{world_.today(),
                        report_.events,
                        report_.tick_index,
                        scratch_,
                        budget_,
                        *executor_,
                        pending_internal_,
                        telemetry_.get(),
                        log_.entries().subspan(log_begin),
                        command_changes.offices,
                        command_changes.servants,
                        command_changes.favor,
                        &content,
                        command_changes.mixed_marriages,
                        command_changes.feuds,
                        command_changes.plots,
                        command_changes.investigations,
                        command_changes.ai,
                        departed_heads,
                        command_changes.arrivals,
                        command_changes.siege_ends,
                        command_changes.guard_changes,
                        command_changes.rebel_ends,
                        command_changes.front_state_changes,
                        command_changes.army_changes,
                        event_dispatcher_ ? &command_changes.religion_changes : nullptr};
    std::size_t system_index = 0;
    for (const auto& system : systems_) {
        SystemRun run;
        run.name = system->name();
        run.cadence = system->cadence();
        if (is_due(run.cadence, report_.events)) {
            PAT_SCOPED_TIMER(telemetry_.get(),
                             telemetry_ ? system_metrics_[system_index] : core::MetricId(),
                             "sim.system");
            const std::uint64_t before = budget_.used();
            system->run(world_, context);
            if (content.goals_enabled &&
                (context.game_end || context.goal_results[game::kPrimarySlot] != game::GoalState::Active ||
                 context.goal_results[game::kSecondarySlot] != game::GoalState::Active)) {
                game::commit_goal_results(world_, context, log_, report_.internal_commands);
                // Immediate receipts can reallocate the journal. Subsequent systems see the new entries.
                context.applied_commands = log_.entries().subspan(log_begin);
            }
            run.ran = true;
            run.wu_used = budget_.used() - before;
        }
        report_.systems.push_back(run);
        ++system_index;
    }

    // Finalize after events.dispatch has rechecked player choices. Only now may an internal
    // receipt extend the log: no system will use the tick's applied_commands span again.
    if (content.game_rules && (!command_changes.decisions.empty() || !world_.game().decisions.empty())) {
        game::finish_key_decisions(
            world_, content, command_changes, event_dispatcher_.get(), log_, report_.internal_commands);
    }

    report_.wu_quota = budget_.quota();
    report_.wu_used = budget_.used();
    report_.over_budget = budget_.over_budget();
    PAT_PROFILE_FRAME_NAMED("sim.tick");
    return report_;
}

void Simulation::run_days(int days) {
    for (int i = 0; i < days; ++i) {
        (void)tick();
    }
}

}  // namespace pat::sim
