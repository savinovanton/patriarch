#pragma once

#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string_view>

#include "decision_submit.hpp"

namespace pat::spike {

/// A family order must refer to the same paused world and choice the player has seen.
/// The runner publishes the end of the current day asynchronously, even after Pause.
class DecisionReview {
public:
    using Snapshot = std::shared_ptr<const sim::World>;
    using Latest = std::function<Snapshot()>;
    using Checkpoint = std::function<std::future<sim::RunnerCheckpoint>()>;
    using Preview = std::function<std::optional<sim::Command>(const sim::World&)>;
    using Paint = std::function<void()>;
    using Finish = std::function<void(bool applied)>;

    DecisionReview(Latest latest,
                   Checkpoint checkpoint,
                   SubmitReviewedDecision submit,
                   Preview preview,
                   Paint paint,
                   Finish finish);
    DecisionReview(const DecisionReview&) = delete;
    DecisionReview& operator=(const DecisionReview&) = delete;

    [[nodiscard]] Snapshot latest() const;
    [[nodiscard]] bool busy() const { return static_cast<bool>(pending_); }
    [[nodiscard]] bool ready() const { return paused_ && seen_ && command_.has_value() && !busy(); }
    [[nodiscard]] std::string_view message() const;

    void start(Snapshot world);
    void reselect();
    void update();
    void frame_presented();
    void confirm();
    /// Multi-choice dialogs compute their command from the very same paused quote, after
    /// the player picks a target. The runner still owns the generation and validation.
    [[nodiscard]] Snapshot selection_world() const { return paused_ ? before_orders_ : Snapshot{}; }
    [[nodiscard]] bool confirm_selection(sim::Command choice);
    void reset();

private:
    struct Ticket {};
    void present(Snapshot world, std::string_view message = {});
    void reconsider(Snapshot world, std::string_view message);
    void complete(const sim::RunnerDecision& result);
    Latest latest_;
    Checkpoint checkpoint_;
    SubmitReviewedDecision submit_;
    Preview preview_;
    Paint paint_;
    Finish finish_;
    std::future<sim::RunnerCheckpoint> pause_;
    Snapshot world_;          // actual boundary used to detect a stale order
    Snapshot before_orders_;  // projected cost after the next day's internal commands
    std::optional<sim::Command> command_;
    std::shared_ptr<Ticket> pending_;
    std::string_view notice_;
    bool paused_ = false;
    bool seen_ = false;
};

}  // namespace pat::spike
