#include "pat/sim/runner.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/query.hpp"

#include <algorithm>
#include <utility>

namespace pat::sim {

SimulationRunner::SimulationRunner(Simulation simulation, RunnerConfig config)
    : simulation_(std::move(simulation)), config_(config),
      dev_events_(simulation_.developer_mode() && simulation_.event_set() != nullptr),
      snapshot_(simulation_.snapshot()), telemetry_(simulation_.telemetry_snapshot()),
      last_publish_(Clock::now()) {
    version_.store(1);
    ticks_done_.store(simulation_.tick_count());
    last_published_tick_ = simulation_.tick_count();
}

SimulationRunner::~SimulationRunner() {
    stop();
}

void SimulationRunner::start() {
    PAT_ASSERT(!thread_.joinable(), "SimulationRunner::start called twice");
    if (thread_.joinable() || stop_requested_.load()) {
        return;
    }
    next_submission_ = simulation_.queued_external_commands();
    std::lock_guard lock(mutex_);
    thread_ = std::thread([this] { run(); });
    running_.store(true);
}

void SimulationRunner::stop() {
    if (!thread_.joinable()) {
        return;
    }
    {
        std::lock_guard lock(mutex_);
        stop_requested_.store(true);
        generation_.fetch_add(1);
    }
    wake_.notify_all();
    thread_.join();
    running_.store(false);
    progress_.notify_all();
}

void SimulationRunner::set_speed(Speed speed) {
    {
        std::lock_guard lock(mutex_);
        speed_.store(speed);
        generation_.fetch_add(1);
    }
    wake_.notify_all();
}

void SimulationRunner::step(int ticks) {
    if (ticks <= 0) {
        return;
    }
    {
        std::lock_guard lock(mutex_);
        pending_steps_.fetch_add(ticks);
        generation_.fetch_add(1);
    }
    wake_.notify_all();
}

bool SimulationRunner::submit(const Command& command) {
    if (!simulation_.submit(command)) {
        return false;
    }
    ++next_submission_;
    return true;
}

bool SimulationRunner::can_review_order() const noexcept {
    return speed_.load() == Speed::Paused && !stop_requested_.load() && pending_steps_.load() == 0 &&
           !decision_requested_.load() && simulation_.queued_external_commands() == 0;
}

std::future<RunnerDecision> SimulationRunner::submit_decision(const Command& command) {
    std::lock_guard lock(mutex_);
    return queue_decision(command);
}

std::future<RunnerDecision>
SimulationRunner::submit_reviewed_decision(const Command& command,
                                           const std::shared_ptr<const World>& before_orders) {
    std::lock_guard lock(mutex_);
    if (!before_orders || !quoted_order_ || !can_review_order() ||
        quoted_order_->generation != generation_.load() || quoted_order_->world.lock() != latest_snapshot() ||
        quoted_order_->before_orders.lock() != before_orders ||
        !validate(*before_orders, command, simulation_.installed_rules())) {
        return {};
    }
    return queue_decision(command);
}

std::future<RunnerDecision> SimulationRunner::queue_decision(const Command& command) {
    if (!running_.load() || stop_requested_.load() || decision_) {
        return {};
    }

    // The tick may begin consuming the queue immediately. It takes this mutex before reporting
    // progress, so a successfully queued decision always has its position registered in time.
    DecisionRequest request{std::promise<RunnerDecision>{}, next_submission_};
    auto future = request.completion.get_future();
    if (!submit(command)) {
        return {};
    }
    quoted_order_.reset();
    decision_.emplace(std::move(request));
    decision_requested_.store(true);
    if (speed_.load() == Speed::Paused) {
        generation_.fetch_add(1);
        wake_.notify_all();
    }
    return future;
}

bool SimulationRunner::request_event_reload(std::shared_ptr<const events::EventSet> set) {
    if (!dev_events_ || !set) {
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        pending_event_set_ = std::move(set);
        generation_.fetch_add(1);
    }
    wake_.notify_all();
    return true;
}

std::future<RunnerCheckpoint> SimulationRunner::request_checkpoint(CheckpointKind kind) {
    std::lock_guard lock(mutex_);
    if (!running_.load() || stop_requested_.load() || checkpoint_) {
        return {};
    }
    if (kind == CheckpointKind::OrderReview) {
        quoted_order_.reset();
        if (!can_review_order()) {
            return {};
        }
    }
    checkpoint_kind_ = kind;
    auto future = checkpoint_.emplace().get_future();
    checkpoint_requested_.store(true);
    wake_.notify_all();
    return future;
}

void SimulationRunner::fulfill_checkpoint() {
    if (!checkpoint_requested_.load()) {
        return;
    }
    // Force publication if a high speed skipped this tick. Reuse an up-to-date snapshot when paused.
    publish(true);
    RunnerCheckpoint point{latest_snapshot(), {}};
    const bool review = checkpoint_kind_ == CheckpointKind::OrderReview;
    const auto generation = generation_.load();
    if (review) {
        // This runs on the simulation thread. Do not hold the controls lock while copying the world.
        if (can_review_order()) {
            point.before_orders = simulation_.order_snapshot();
        }
    } else {
        const auto pending = simulation_.pending_internal();
        point.pending_internal.assign(pending.begin(), pending.end());
    }
    std::lock_guard lock(mutex_);
    if (review) {
        if (point.before_orders && can_review_order() && generation == generation_.load() &&
            !pending_event_set_) {
            quoted_order_ = OrderQuote{point.world, point.before_orders, generation};
        } else {
            point = {};
        }
    }
    checkpoint_->set_value(std::move(point));
    checkpoint_.reset();
    checkpoint_requested_.store(false);
}

void SimulationRunner::finish_decision(RunnerDecision result) {
    decision_->completion.set_value(std::move(result));
    decision_.reset();
    decision_requested_.store(false);
}

void SimulationRunner::reload_pending_events() {
    std::shared_ptr<const events::EventSet> set;
    {
        std::lock_guard lock(mutex_);
        set = std::move(pending_event_set_);
    }
    if (set && simulation_.reload_events(std::move(set))) {
        publish(true, true);
    }
}

bool SimulationRunner::wait_for_ticks(std::int64_t target, std::chrono::milliseconds timeout) const {
    std::unique_lock lock(mutex_);
    return progress_.wait_for(lock, timeout, [&] {
        return ticks_done_.load() >= target || !running_.load();
    }) && ticks_done_.load() >= target;
}

Simulation& SimulationRunner::simulation_when_stopped() {
    PAT_ASSERT(!thread_.joinable(), "the simulation thread is still running");
    return simulation_;
}

bool SimulationRunner::take_step() noexcept {
    int expected = pending_steps_.load();
    while (expected > 0) {
        if (pending_steps_.compare_exchange_weak(expected, expected - 1)) {
            return true;
        }
    }
    return false;
}

void SimulationRunner::wait_for_change(Clock::time_point deadline,
                                       bool has_deadline,
                                       std::uint64_t seen_generation) {
    std::unique_lock lock(mutex_);
    // A checkpoint wakes the worker without resetting the deadline of the next simulation tick.
    const auto changed = [&] {
        return stop_requested_.load() || generation_.load() != seen_generation ||
               checkpoint_requested_.load();
    };
    if (has_deadline) {
        wake_.wait_until(lock, deadline, changed);
    } else {
        wake_.wait(lock, changed);
    }
}

void SimulationRunner::publish(bool force, bool world_changed) {
    const std::int64_t tick = simulation_.tick_count();
    if (tick == last_published_tick_ && !world_changed) {
        return;  // nothing new
    }
    const auto now = Clock::now();
    const auto min_interval =
        std::chrono::duration<double>(1.0 / std::max(config_.max_snapshots_per_second, 1.0));
    if (!force && now - last_publish_ < min_interval) {
        return;
    }
    snapshot_.store(simulation_.snapshot());
    telemetry_.store(simulation_.telemetry_snapshot());
    version_.fetch_add(1);
    last_published_tick_ = tick;
    last_publish_ = now;
}

void SimulationRunner::tick_once() {
    const auto log_begin = simulation_.command_log().size();
    const auto status_before = simulation_.world().game().setup.status;
    const auto flags_before = simulation_.world().game().setup.flags;
    const auto& report = simulation_.tick();
    const auto count = report.external_commands.applied + report.external_commands.rejected;
    const auto& game_after = simulation_.world().game().setup;
    const bool pause_for_game_end =
        config_.pause_on_game_end && game::reached_game_end(status_before, flags_before, game_after);
    if (config_.pause_on_events && events::autopause_pending(simulation_.world())) {
        speed_.store(Speed::Paused);
    }
    {
        // Updating the counter under the mutex pairs with the waiters in wait_for_ticks().
        std::lock_guard lock(mutex_);
        if (pause_for_game_end) {
            // End an existing step burst before publishing the boundary to waiting readers.
            speed_.store(Speed::Paused);
            pending_steps_.store(0);
            generation_.fetch_add(1);
            publish(true);
        }
        ticks_done_.store(simulation_.tick_count());
        if (decision_) {
            auto offset = decision_->position - external_processed_;
            if (offset < count) {
                RunnerDecision result;
                for (const auto& entry : simulation_.command_log().entries().subspan(log_begin)) {
                    if (entry.source != CommandSource::External) {
                        continue;
                    }
                    if (offset == 0) {
                        publish(true);
                        result = {latest_snapshot(), entry.outcome};
                        break;
                    }
                    --offset;
                }
                PAT_ASSERT(result.world, "processed external command has a command log entry");
                finish_decision(std::move(result));
            }
        }
    }
    external_processed_ += count;
    progress_.notify_all();
}

void SimulationRunner::run() {
    auto next_tick = Clock::now();

    while (!stop_requested_.load()) {
        const std::uint64_t seen = generation_.load();
        if (dev_events_) {
            reload_pending_events();
        }
        fulfill_checkpoint();
        const Speed speed = speed_.load();
        const double rate = config_.days_per_second[static_cast<std::size_t>(speed)];

        const bool requested = take_step() || (speed == Speed::Paused && decision_requested_.load());
        // A stop observed while servicing a checkpoint wins over a still unstarted decision.
        if (stop_requested_.load()) {
            break;
        }
        if (requested) {
            tick_once();
            publish(pending_steps_.load() == 0 && speed == Speed::Paused);
            continue;
        }

        if (speed == Speed::Paused) {
            publish(true);  // make sure the UI sees the final state before we sleep
            if (pending_steps_.load() == 0 && !stop_requested_.load()) {
                wait_for_change({}, false, seen);
            }
            next_tick = Clock::now();
            continue;
        }

        if (rate <= 0.0) {  // Unlimited
            tick_once();
            publish(false);
            continue;
        }

        const auto now = Clock::now();
        if (now < next_tick) {
            wait_for_change(next_tick, true, seen);
            if (generation_.load() != seen) {
                next_tick = Clock::now();  // speed changed: restart pacing from now
            }
            continue;
        }

        tick_once();
        // Finite speeds are at most a few dozen ticks per second, so publish every tick.
        publish(rate <= config_.max_snapshots_per_second);
        const auto period =
            std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / rate));
        next_tick += period;
        if (Clock::now() - next_tick > std::chrono::milliseconds(250)) {
            next_tick =
                Clock::now();  // we fell behind (slow machine or breakpoint): do not burst to catch up
        }
    }

    publish(true);
    fulfill_checkpoint();
    {
        std::lock_guard lock(mutex_);
        if (decision_) {
            finish_decision({});
        }
    }
    running_.store(false);
    progress_.notify_all();
}

}  // namespace pat::sim
