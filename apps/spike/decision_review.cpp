#include "decision_review.hpp"

#include <chrono>
#include <utility>

namespace pat::spike {

DecisionReview::DecisionReview(Latest latest, Checkpoint checkpoint, SubmitDecision submit,
                               Preview preview, Paint paint, Finish finish)
    : latest_(std::move(latest)), checkpoint_(std::move(checkpoint)), submit_(std::move(submit)),
      preview_(std::move(preview)), paint_(std::move(paint)), finish_(std::move(finish)) {}

DecisionReview::Snapshot DecisionReview::latest() const {
    return latest_ && checkpoint_ && submit_ ? latest_() : Snapshot{};
}

std::string_view DecisionReview::message() const {
    if (!paused_)
        return pause_.valid() ? "house.council.pause_waiting" : "house.council.pause_unavailable";
    return notice_;
}

void DecisionReview::start(Snapshot world) {
    reset();
    pause_ = checkpoint_();
    present(std::move(world));
}

void DecisionReview::present(Snapshot world, std::string_view message) {
    if (!world) {
        reset();
        finish_(false);
        return;
    }
    world_ = std::move(world);
    seen_ = false;
    notice_ = message;
    command_ = preview_(*world_);
    paint_();
}

void DecisionReview::reselect() {
    if (world_ && !busy())
        present(latest_());
}

void DecisionReview::update() {
    if (!world_ || busy())
        return;
    if (!paused_) {
        // A previous order can still own the checkpoint slot after its window closed.
        if (!pause_.valid()) {
            pause_ = checkpoint_();
            if (pause_.valid())
                paint_();
        }
        if (!pause_.valid() || pause_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        Snapshot checkpoint;
        try {
            checkpoint = pause_.get().world;
        } catch (const std::future_error&) {
            // The request can be retried on the next update. Cancel remains available.
        }
        if (!checkpoint) {
            paint_();
            return;
        }
        paused_ = true;
        present(std::move(checkpoint));
    }

    auto current = latest_();
    if (current != world_)
        present(std::move(current), "house.council.changed");
}

void DecisionReview::frame_presented() {
    if (paused_ && !seen_ && !busy()) {
        seen_ = true;
        paint_();
    }
}

void DecisionReview::confirm() {
    if (!ready())
        return;
    auto current = latest_();
    if (current != world_) {
        present(std::move(current), "house.council.changed");
        return;
    }

    // Only the active review keeps the ticket alive. A late reply cannot touch a new order,
    // a replaced session, or a destroyed dialog.
    pending_ = std::make_shared<Ticket>();
    std::weak_ptr<Ticket> ticket = pending_;
    auto order = std::move(*command_);
    command_.reset();
    paint_();
    const bool submitted = submit_(order, [this, ticket](const sim::RunnerDecision& result) {
        if (!ticket.expired())
            complete(result);
    });
    if (!submitted && !ticket.expired()) {
        pending_.reset();
        present(latest_(), "house.council.not_sent");
    }
}

void DecisionReview::complete(const sim::RunnerDecision& result) {
    pending_.reset();
    if (result.world && result.outcome == sim::Rejection::None) {
        reset();
        finish_(true);
    } else {
        present(result.world, "house.council.rejected");
    }
}

void DecisionReview::reset() {
    pending_.reset();
    command_.reset();
    world_.reset();
    pause_ = {};
    paused_ = false;
    seen_ = false;
    notice_ = {};
}

}  // namespace pat::spike
