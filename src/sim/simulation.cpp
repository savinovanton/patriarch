#include "pat/sim/simulation.hpp"

#include "pat/core/assert.hpp"
#include "pat/core/profile.hpp"
#include "pat/sim/command_changes.hpp"
#include "pat/sim/court/appointment.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/reconcile.hpp"
#include "pat/sim/religion/faith_policy.hpp"
#include "pat/sim/succession.hpp"
#include "pat/sim/succession_disputes.hpp"
#include "pat/sim/succession_regency.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace pat::sim {

namespace {
void bind_cooperation_rules(World& world, const SimulationConfig& config) {
    if (config.relations_rules)
        world.set_cooperation_rules(*config.relations_rules);
    else
        world.set_cooperation_rules({});
}
}  // namespace

Simulation::Simulation(World world, SimulationConfig config)
    : world_(std::move(world)), config_(config), executor_(std::make_unique<SerialExecutor>()),
      external_(std::make_unique<core::SpscQueue<Command>>(config.external_queue_capacity)),
      scratch_(config.scratch_block_bytes) {
    bind_cooperation_rules(world_, config_);
}

void Simulation::set_relations_content(std::shared_ptr<const RelationsRules> rules) {
    config_.relations_rules = std::move(rules);
    bind_cooperation_rules(world_, config_);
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

void Simulation::set_event_dispatcher(std::shared_ptr<const events::EventSet> set,
                                      std::shared_ptr<events::Dispatcher> dispatcher) {
    PAT_ASSERT(tick_count() == 0, "install the event dispatcher before the first tick");
    config_.event_settings = std::shared_ptr<const events::EventSettings>(set, &set->settings);
    event_set_ = std::move(set);
    event_dispatcher_ = std::move(dispatcher);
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
    bind_cooperation_rules(world_, config_);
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

const TickReport& Simulation::tick() {
    PAT_PROFILE_SCOPE("sim.tick");
    core::TelemetryFrame telemetry_frame(telemetry_.get(), tick_count() + 1);
    core::ScopedTimer tick_timer(telemetry_.get(), telemetry_metrics_.tick);

    // 1. calendar
    report_.events = world_.advance_day();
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
    const CommandContent content{.traits = config_.traits.get(),
                                 .economy = config_.economy_rules.get(),
                                 .marriage = config_.marriage_rules.get(),
                                 .succession = config_.succession_rules.get(),
                                 .faith = church.active_or(config_.faith_policy.get()),
                                 .events = config_.event_settings.get(),
                                 .court = config_.court_rules.get(),
                                 .emperor = config_.emperor_source.get(),
                                 .servant_names = config_.servant_names.get(),
                                 .event_set = event_set_.get(),
                                 .developer_mode = developer_mode_,
                                 .relations = config_.relations_rules.get(),
                                 .army = config_.army_rules.get(),
                                 .crisis = config_.crisis_rules.get(),
                                 .ai = config_.ai_rules.get(),
                                 .influence = config_.influence_rules.get(),
                                 .founding = config_.founding_rules.get(),
                                 .religion = config_.religion_rules.get(),
                                 .start_boundary = report_.tick_index == 1};

    // 2. commands emitted by systems during the previous tick
    const std::size_t log_begin = log_.size();
    CommandChanges command_changes{log_begin};
    report_.internal_commands = {};
    const auto apply_internal = [&](std::span<const Command> commands,
                                    std::vector<DepartedHead>* deaths = nullptr) {
        if (commands.empty())
            return;
        const auto result = process_commands(
            world_, commands, CommandSource::Internal, log_, content, deaths, nullptr, &command_changes);
        report_.internal_commands.applied += result.applied;
        report_.internal_commands.rejected += result.rejected;
    };
    const auto end_due_regencies = [&] {
        if (content.succession == nullptr) {
            return;
        }
        std::vector<Command> changes;
        for (const auto& row : world_.family().regencies) {
            if (const auto reason = regency_end_due(world_, row)) {
                changes.push_back({{}, cmd::DismissRegent{row.dynasty, *reason, row.ward}});
            }
        }
        apply_internal(changes);
    };
    {
        PAT_SCOPED_TIMER(telemetry_.get(), telemetry_metrics_.internal, "sim.commands.internal");
        // A ward comes of age on this date, before the queued commands can use a regent's authority.
        end_due_regencies();
        if (!pending_internal_.empty()) {
            batch_ = std::move(pending_internal_);
            pending_internal_.clear();
            apply_internal(batch_, vacancies);
        }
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
                apply_internal({&*command, 1}, vacancies);
            }
            continue;
        }
        const CharacterId successor = fallback_successor(world_, dynasty, predecessor);
        if (successor.valid()) {
            const Command appointment{{}, cmd::SetDynastyHead{dynasty, successor}};
            apply_internal({&appointment, 1});
        }
    }

    // Deaths can remove or change a dispute caretaker, or invalidate an unrelated dynasty's regent.
    if (content.succession != nullptr) {
        end_due_regencies();
        for (const auto& dispute : world_.family().disputes) {
            if (const auto appointment = choose_regent(world_, *content.succession, dispute.dynasty)) {
                const Command command{{}, *appointment};
                apply_internal({&command, 1});
            }
        }
    }

    // court.holders checks the final state of the command boundary before the economy and event systems.
    if (content.court != nullptr) {
        apply_internal(due_office_releases(world_, *content.court));
        apply_internal(due_servant_releases(world_, *content.court));
        retire_closed_vacancies(world_, *content.court);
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
                            apply_internal({&command, 1});
                        }
                    }
                }
            }
            if (world_.today().ymd().day == 2)
                apply_internal(new_court_vacancies(world_, *content.court));
        }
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
                        command_changes.feuds};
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
            run.ran = true;
            run.wu_used = budget_.used() - before;
        }
        report_.systems.push_back(run);
        ++system_index;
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
