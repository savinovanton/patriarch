#pragma once

#include "pat/core/arena.hpp"
#include "pat/core/spsc_queue.hpp"
#include "pat/core/telemetry.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/system.hpp"
#include "pat/sim/task_executor.hpp"
#include "pat/sim/work_budget.hpp"
#include "pat/sim/world.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::sim {

namespace economy {
struct EconomyRules;
}

namespace events {
class Dispatcher;
}

struct SimulationConfig {
    std::uint64_t wu_per_tick = 1'000'000;
    std::size_t external_queue_capacity = 4096;
    std::size_t scratch_block_bytes = 64 * 1024;
    std::shared_ptr<const TraitCatalog> traits = {};
    /// The rules that the commands of the economy are validated and applied by (the building types
    /// of StartConstruction, E9-T16). install_economy_systems sets it; null = such commands are refused.
    std::shared_ptr<const economy::EconomyRules> economy_rules = {};
    /// Immutable command content, retained for live commands and replay. Null uses default rules.
    std::shared_ptr<const MarriageRules> marriage_rules = {};
    /// Owns the policy object only: any borrowed house-faith table and strings must outlive its use.
    std::shared_ptr<const FaithPolicy> faith_policy = {};
    /// Immutable command content and optional law policy. Null policy preserves E7 succession.
    std::shared_ptr<const SuccessionRules> succession_rules = {};
    std::shared_ptr<const SuccessionPolicy> succession_policy = {};
    /// The settings of the event engine (DeferEvent, SetEventSettings, E11-T12); install_event_systems
    /// sets them. Null uses the defaults.
    std::shared_ptr<const events::EventSettings> event_settings = {};
    /// Enables court commands and the court.holders boundary pass. No rules means the court is off.
    std::shared_ptr<const CourtRules> court_rules = {};
    // Opening districts for new provincial seats. Empty keeps the unrestricted scenario rule.
    std::vector<ProvinceId> court_region = {};
    std::shared_ptr<const EmperorSource> emperor_source = {};
    std::shared_ptr<const ServantNames> servant_names = {};
    std::shared_ptr<const RelationsRules> relations_rules = {};
    std::shared_ptr<const army::ArmyRules> army_rules = {};
    std::shared_ptr<const army::Routes> army_routes = {};
    std::shared_ptr<const crisis::CrisisRules> crisis_rules = {};
    std::shared_ptr<const ai::AiRules> ai_rules = {};
    std::shared_ptr<const InfluenceRules> influence_rules = {};
    std::shared_ptr<const game::FoundingRules> founding_rules = {};
    std::shared_ptr<const religion::ReligionRules> religion_rules = {};
    economy::EconomyHooks economy_hooks{};
    /// Enables the player decision journal for sessions which support it.
    std::shared_ptr<const game::GameRules> game_rules = {};
    bool goals_enabled = false;
    /// Process the initial world date on tick one when starting or replaying a campaign.
    bool process_start_date = false;
};

struct SystemRun {
    std::string_view name;
    Cadence cadence = Cadence::Daily;
    bool ran = false;
    std::uint64_t wu_used = 0;
};

/// What happened during the last tick (reused between ticks; copy it if you need to keep it).
struct TickReport {
    Date date;
    TickEvents events;
    std::int64_t tick_index = 0;
    ApplyStats internal_commands;  // queued by systems or issued as same-tick boundary followups
    ApplyStats external_commands;  // submitted from outside (UI)
    std::uint64_t wu_quota = 0;
    std::uint64_t wu_used = 0;
    bool over_budget = false;
    std::vector<SystemRun> systems;  // one entry per registered system, in execution order
};

/// The simulation loop: owns the world and processes one day per tick.
///
/// One tick:
///   1. the calendar begins the tick on its scheduled date;
///   2. commands emitted by systems during the previous tick are validated and applied (Internal);
///   3. commands submitted from outside are validated and applied (External);
///      state-based succession and office releases become Internal commands at the same boundary;
///   4. every due system runs, in registration order.
/// Only 2 and 3 change the world outside of systems, so replaying the External entries of the
/// command log at the same dates reproduces the run exactly.
///
/// Thread rules: tick(), add_system() and all accessors belong to the simulation thread.
/// submit() may be called by ONE other thread (the UI); that is the only cross-thread entry point.
class Simulation {
public:
    explicit Simulation(World world, SimulationConfig config = {});

    // Movable so that factories can return a Simulation by value. Never move one while another
    // thread may still call submit().
    Simulation(Simulation&&) noexcept = default;
    Simulation& operator=(Simulation&&) noexcept = default;
    Simulation(const Simulation&) = delete;
    Simulation& operator=(const Simulation&) = delete;

    /// Registers a system; call before the first tick. Names must be unique.
    void add_system(std::unique_ptr<System> system);
    void set_executor(std::unique_ptr<TaskExecutor> executor);
    /// Gives the economy commands their rules (see SimulationConfig::economy_rules); call before the
    /// first tick. Content, not state: it is not saved and does not enter the hash.
    void set_economy_rules(std::shared_ptr<const economy::EconomyRules> rules) {
        config_.economy_rules = std::move(rules);
    }
    /// Shares the immutable family content with commands and installed family systems. Call before
    /// the first tick. Any strings borrowed by the faith policy must outlive the simulation.
    void set_family_content(std::shared_ptr<const MarriageRules> rules,
                            std::shared_ptr<const FaithPolicy> faith = {}) {
        config_.marriage_rules = std::move(rules);
        config_.faith_policy = std::move(faith);
    }

    /// Shares the law policy and command rules with the installed succession system.
    void set_succession_content(std::shared_ptr<const SuccessionRules> rules,
                                std::shared_ptr<const SuccessionPolicy> policy) {
        config_.succession_rules = std::move(rules);
        config_.succession_policy = std::move(policy);
    }

    void set_religion_content(std::shared_ptr<const religion::ReligionRules> rules) {
        config_.religion_rules = std::move(rules);
    }
    void set_religion_effect_source(std::shared_ptr<const economy::ReligionEffectSource> source) {
        config_.economy_hooks.religion = std::move(source);
        world_.set_economy_hooks(config_.economy_hooks);
    }

    void set_crisis_content(std::shared_ptr<const crisis::CrisisRules> rules);

    /// Shares the relations balance with commands. Set when installing the relations systems.
    void set_relations_content(std::shared_ptr<const RelationsRules> rules);
    void set_ai_rules(std::shared_ptr<const ai::AiRules> rules);

    /// Shares the settings of the event engine with its commands. Call before the first tick.
    void set_event_settings(std::shared_ptr<const events::EventSettings> settings) {
        config_.event_settings = std::move(settings);
    }

    /// Called by install_event_systems before the first tick.
    void set_event_dispatcher(std::shared_ptr<const events::EventSet> set,
                              std::shared_ptr<events::Dispatcher> dispatcher);
    /// Enable authoring commands before starting the simulation runner.
    void set_developer_mode(bool enabled) noexcept { developer_mode_ = enabled; }
    [[nodiscard]] bool developer_mode() const noexcept { return developer_mode_; }
    [[nodiscard]] const std::shared_ptr<const events::EventSet>& event_set() const noexcept {
        return event_set_;
    }
    /// Replace compiled event content between ticks. A rules change marks the command log.
    [[nodiscard]] bool reload_events(std::shared_ptr<const events::EventSet> set);

    /// Shares court rules, the optional emperor source and E7 name pools. Call before the first tick.
    void set_court_content(std::shared_ptr<const CourtRules> rules,
                           std::shared_ptr<const EmperorSource> emperor = {},
                           std::shared_ptr<const ServantNames> names = {}) {
        config_.court_rules = std::move(rules);
        config_.emperor_source = std::move(emperor);
        config_.servant_names = std::move(names);
    }

    [[nodiscard]] const std::shared_ptr<const TraitCatalog>& trait_catalog() const noexcept {
        return config_.traits;
    }

    [[nodiscard]] const std::shared_ptr<const SuccessionRules>& succession_rules() const noexcept {
        return config_.succession_rules;
    }

    [[nodiscard]] const std::shared_ptr<const CourtRules>& court_rules() const noexcept {
        return config_.court_rules;
    }
    [[nodiscard]] const std::shared_ptr<const army::ArmyRules>& army_rules() const noexcept {
        return config_.army_rules;
    }
    [[nodiscard]] const std::shared_ptr<const army::Routes>& army_routes() const noexcept {
        return config_.army_routes;
    }
    [[nodiscard]] const std::shared_ptr<const crisis::CrisisRules>& crisis_rules() const noexcept {
        return config_.crisis_rules;
    }
    [[nodiscard]] const std::shared_ptr<const religion::ReligionRules>& religion_rules() const noexcept {
        return config_.religion_rules;
    }

    /// Borrowed session balances, fixed before the first tick. No world reference, per-tick faith
    /// adapter or hot-reloadable event set. The caller must not outlive this simulation's content.
    [[nodiscard]] CommandContent installed_rules() const noexcept;

    /// Diagnostic observer, independent of World/save/replay. Enable after registering systems;
    /// add_system() disables it, restore_state() clears its window. Simulation thread, between ticks.
    [[nodiscard]] core::Result<void> enable_telemetry(std::size_t window = 1024);
    void disable_telemetry();
    [[nodiscard]] core::Telemetry* telemetry() noexcept { return telemetry_.get(); }
    [[nodiscard]] const core::Telemetry* telemetry() const noexcept { return telemetry_.get(); }
    /// Detached summary for publication to an overlay. Allocates/sorts; call outside the tick.
    [[nodiscard]] std::shared_ptr<const core::TelemetrySnapshot> telemetry_snapshot() const;

    /// Queues a command from the producer thread. Returns false if the queue is full.
    [[nodiscard]] bool submit(const Command& command) { return external_->try_push(command); }

    /// Exact count while stopped, for handing an existing queue over to a runner.
    [[nodiscard]] std::size_t queued_external_commands() const noexcept { return external_->size_approx(); }

    /// Processes the next scheduled date.
    const TickReport& tick();
    [[nodiscard]] Date next_tick_date() const noexcept;
    /// Convenience for tests and tools: runs `days` ticks.
    void run_days(int days);

    /// Replaces the world and the not-yet-applied internal commands (loading a save). The command
    /// log starts empty again. Simulation thread only.
    void restore_state(World world, std::vector<Command> pending_internal);
    /// Commands emitted by systems that will be applied at the start of the next tick.
    [[nodiscard]] std::span<const Command> pending_internal() const noexcept { return pending_internal_; }

    [[nodiscard]] const World& world() const noexcept { return world_; }
    [[nodiscard]] std::shared_ptr<const World> snapshot() const { return world_.snapshot(); }
    /// Projects the next tick through its due and pending internal commands. Simulation thread only.
    /// The returned copy is the world before the external queue and the systems run.
    [[nodiscard]] std::shared_ptr<const World> order_snapshot() const;
    [[nodiscard]] const CommandLog& command_log() const noexcept { return log_; }
    [[nodiscard]] const TickReport& last_report() const noexcept { return report_; }
    [[nodiscard]] std::int64_t tick_count() const noexcept { return world_.calendar().tick_count(); }
    [[nodiscard]] std::size_t system_count() const noexcept { return systems_.size(); }

private:
    [[nodiscard]] CommandContent day_rules(const FaithPolicy* faith, std::int64_t tick) const noexcept;

    World world_;
    SimulationConfig config_;
    std::shared_ptr<const events::EventSet> event_set_;
    std::shared_ptr<events::Dispatcher> event_dispatcher_;
    bool developer_mode_ = false;
    std::vector<std::unique_ptr<System>> systems_;
    std::unique_ptr<TaskExecutor> executor_;
    std::unique_ptr<core::SpscQueue<Command>> external_;  // heap-allocated so Simulation stays movable
    std::vector<Command> pending_internal_;
    std::vector<Command> batch_;
    CommandLog log_;
    core::Arena scratch_;
    WorkBudget budget_;
    TickReport report_;
    struct TelemetryMetrics {
        core::MetricId tick, weekly, monthly, quarterly, yearly, internal, external;
    } telemetry_metrics_;
    std::unique_ptr<core::Telemetry> telemetry_;
    std::vector<core::MetricId> system_metrics_;
};

}  // namespace pat::sim
