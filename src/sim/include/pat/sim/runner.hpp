#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace pat::sim {

/// Game speed. Paused stops the clock (explicit step() calls still run); Unlimited ticks as fast as
/// the machine allows (tools, benchmarks, fast-forward) - days are never skipped at any speed.
enum class Speed : std::uint8_t { Paused = 0, X1, X2, X3, X4, X5, Unlimited };

inline constexpr std::size_t kSpeedCount = 7;

struct RunnerConfig {
    /// Target days per second for each speed (Paused is ignored; 0 means "no pacing" and is used
    /// by Unlimited). NFR-PERF-2: speed 5 must reach at least 20 days/s on the target hardware.
    std::array<double, kSpeedCount> days_per_second = {0.0, 1.0, 3.0, 8.0, 20.0, 40.0, 0.0};
    /// Upper bound for published snapshots (the UI does not need more than its frame rate).
    double max_snapshots_per_second = 60.0;
    /// The game setting "pause on events" (docs/dev/event-engine.md section 10.5): after a tick that left an
    /// modal event with autopause or an unread critical notification, the speed becomes Paused at the
    /// tick boundary so the player can see it in the latest snapshot. A setting of
    /// the runner, not of the world: it never enters saves, hashes or replays.
    bool pause_on_events = false;
    /// Pause and publish the tick that ends the game or sets the sandbox summary flag.
    bool pause_on_game_end = false;
};

enum class CheckpointKind { Save, OrderReview };

/// A read-only save point at a single tick boundary. A UI snapshot alone lacks pending commands.
struct RunnerCheckpoint {
    std::shared_ptr<const World> world;
    std::vector<Command> pending_internal;
    /// Order review only. The copy after tomorrow's internal commands is never used for saves.
    std::shared_ptr<const World> before_orders{};
};

/// Result of an external command and the immutable snapshot of the day that processed it.
struct RunnerDecision {
    std::shared_ptr<const World> world;  ///< null if the runner stopped before processing the command
    Rejection outcome = Rejection::None;
};

/// Runs a Simulation on its own thread and publishes immutable snapshots for the UI (ADR-0001/0002).
///
/// Threads:
///   * the simulation thread (owned by the runner) is the only one that ticks the simulation;
///   * one UI thread controls the runner and submits commands; snapshots and read-only counters
///     are safe from any number of threads.
/// Readers never wait for a tick: they receive the last published `shared_ptr<const World>`.
class SimulationRunner {
public:
    using Clock = std::chrono::steady_clock;

    explicit SimulationRunner(Simulation simulation, RunnerConfig config = {});
    ~SimulationRunner();

    SimulationRunner(const SimulationRunner&) = delete;
    SimulationRunner& operator=(const SimulationRunner&) = delete;

    /// Starts the simulation thread (initially Paused). Call once.
    void start();
    /// Stops the thread after the current tick and publishes a final snapshot. Idempotent.
    void stop();

    void set_speed(Speed speed);
    [[nodiscard]] Speed speed() const noexcept { return speed_.load(); }
    /// Requests `ticks` extra ticks that run regardless of the speed (useful while paused).
    void step(int ticks);

    /// Queues a command for the next tick boundary. Returns false if the command queue is full.
    [[nodiscard]] bool submit(const Command& command);

    /// Queues one tracked command. A paused runner advances to the boundary needed to process it.
    /// The future is invalid if the runner is inactive, the queue is full or a decision is pending.
    [[nodiscard]] std::future<RunnerDecision> submit_decision(const Command& command);

    /// Queues a reviewed order only against the non-null `before_orders` from the last order review
    /// checkpoint, while the boundary is still paused and the command passes validation there.
    [[nodiscard]] std::future<RunnerDecision>
    submit_reviewed_decision(const Command& command, const std::shared_ptr<const World>& before_orders);

    /// Requests the latest validated event set at the next safe boundary, also while paused.
    [[nodiscard]] bool request_event_reload(std::shared_ptr<const events::EventSet> set);

    /// Request a checkpoint between ticks, also while paused. An invalid future means the runner
    /// is not running, is stopping or already has an outstanding request. stop() drains accepted requests.
    /// An order review can be unavailable while a step or another external command is pending.
    [[nodiscard]] std::future<RunnerCheckpoint>
    request_checkpoint(CheckpointKind kind = CheckpointKind::Save);

    /// The most recently published state; never null. Cheap to call every frame.
    [[nodiscard]] std::shared_ptr<const World> latest_snapshot() const { return snapshot_.load(); }
    /// Read-only session balances for snapshot queries. A live runner never replaces these
    /// objects. Borrow the pointers only for the current call, before stopping or replacing the runner.
    [[nodiscard]] CommandContent installed_rules() const noexcept { return simulation_.installed_rules(); }

    /// Latest detached telemetry summary, or null when disabled. Safe for overlay readers.
    [[nodiscard]] std::shared_ptr<const core::TelemetrySnapshot> latest_telemetry() const {
        return telemetry_.load();
    }
    /// Increases every time a new snapshot is published.
    [[nodiscard]] std::uint64_t snapshot_version() const noexcept { return version_.load(); }
    [[nodiscard]] std::int64_t ticks_done() const noexcept { return ticks_done_.load(); }
    [[nodiscard]] bool running() const noexcept { return running_.load(); }

    /// Blocks until `target` ticks have been executed or the timeout passes. Returns whether the
    /// target was reached.
    [[nodiscard]] bool wait_for_ticks(std::int64_t target, std::chrono::milliseconds timeout) const;

    /// Access to the simulation for inspection after stop() (the thread must not be running).
    [[nodiscard]] Simulation& simulation_when_stopped();

private:
    struct DecisionRequest {
        std::promise<RunnerDecision> completion;
        std::uint64_t position;
    };

    struct OrderQuote {
        std::weak_ptr<const World> world;
        std::weak_ptr<const World> before_orders;
        std::uint64_t generation;
    };

    void run();
    bool take_step() noexcept;
    void reload_pending_events();
    void fulfill_checkpoint();
    [[nodiscard]] bool can_review_order() const noexcept;
    [[nodiscard]] std::future<RunnerDecision> queue_decision(const Command& command);  // mutex_ held
    void finish_decision(RunnerDecision result);                                       // mutex_ held
    void tick_once();
    void publish(bool force, bool world_changed = false);
    void wait_for_change(Clock::time_point deadline, bool has_deadline, std::uint64_t seen_generation);

    Simulation simulation_;
    RunnerConfig config_;
    const bool dev_events_;

    std::thread thread_;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<Speed> speed_{Speed::Paused};
    std::atomic<int> pending_steps_{0};
    std::atomic<std::uint64_t> generation_{0};  // bumped by every control change to wake the thread

    mutable std::mutex mutex_;
    std::shared_ptr<const events::EventSet> pending_event_set_;  // guarded by mutex_
    std::optional<std::promise<RunnerCheckpoint>> checkpoint_;   // guarded by mutex_
    std::atomic<bool> checkpoint_requested_{false};              // avoid taking mutex_ on every tick
    CheckpointKind checkpoint_kind_ = CheckpointKind::Save;      // published by checkpoint_requested_
    std::optional<OrderQuote> quoted_order_;                     // guarded by mutex_
    std::optional<DecisionRequest> decision_;                    // guarded by mutex_
    std::atomic<bool> decision_requested_{false};                // lets the paused worker advance
    std::uint64_t next_submission_ = 0;                          // producer thread only
    std::uint64_t external_processed_ = 0;                       // simulation thread only
    std::condition_variable wake_;
    mutable std::condition_variable progress_;

    std::atomic<std::int64_t> ticks_done_{0};
    std::atomic<std::shared_ptr<const World>> snapshot_;
    std::atomic<std::shared_ptr<const core::TelemetrySnapshot>> telemetry_;
    std::atomic<std::uint64_t> version_{0};
    std::int64_t last_published_tick_ = -1;  // simulation thread only
    Clock::time_point last_publish_;         // simulation thread only
};

}  // namespace pat::sim
