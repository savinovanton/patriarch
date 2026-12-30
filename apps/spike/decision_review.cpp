#include "decision_review.hpp"

#include <chrono>
#include <utility>

namespace pat::spike {

DecisionReview::DecisionReview(Latest latest,
                               Checkpoint checkpoint,
                               SubmitReviewedDecision submit,
                               Preview preview,
                               Paint paint,
                               Finish finish)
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
    command_ = preview_(before_orders_ ? *before_orders_ : *world_);
    paint_();
}

void DecisionReview::reconsider(Snapshot world, std::string_view message) {
    if (before_orders_) {
        // A projection is tied to one boundary. Never enable the order on an unquoted replacement.
        before_orders_.reset();
        paused_ = false;
        pause_ = {};
    }
    present(std::move(world), message);
}

void DecisionReview::reselect() {
    if (!world_ || busy())
        return;
    auto current = latest_();
    if (current != world_)
        reconsider(std::move(current), "house.council.changed");
    else
        present(std::move(current));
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
            auto point = pause_.get();
            checkpoint = std::move(point.world);
            before_orders_ = std::move(point.before_orders);
        } catch (const std::future_error&) {
            // The request can be retried on the next update. Cancel remains available.
        }
        if (!checkpoint) {
            paint_();
            return;
        }
        paused_ = true;
        present(std::move(checkpoint), notice_);
    }

    auto current = latest_();
    if (current != world_)
        reconsider(std::move(current), "house.council.changed");
}

void DecisionReview::frame_presented() {
    if (paused_ && !seen_ && !busy()) {
        seen_ = true;
        paint_();
    }
}

bool DecisionReview::confirm_selection(sim::Command choice) {
    if (!before_orders_ || !paused_ || !seen_ || busy() || command_)
        return false;
    command_ = std::move(choice);
    confirm();
    return true;
}

void DecisionReview::confirm() {
    if (!ready())
        return;
    auto current = latest_();
    if (current != world_) {
        reconsider(std::move(current), "house.council.changed");
        return;
    }

    // Only the active review keeps the ticket alive. A late reply cannot touch a new order,
    // a replaced session, or a destroyed dialog.
    pending_ = std::make_shared<Ticket>();
    std::weak_ptr<Ticket> ticket = pending_;
    auto order = std::move(*command_);
    command_.reset();
    paint_();
    const bool submitted = submit_(
        order,
        [this, ticket](const sim::RunnerDecision& result) {
            if (!ticket.expired())
                complete(result);
        },
        before_orders_);
    if (!submitted && !ticket.expired()) {
        pending_.reset();
        reconsider(latest_(), "house.council.not_sent");
    }
}

void DecisionReview::complete(const sim::RunnerDecision& result) {
    pending_.reset();
    if (result.world && result.outcome == sim::Rejection::None) {
        reset();
        finish_(true);
    } else {
        reconsider(result.world, "house.council.rejected");
    }
}

void DecisionReview::reset() {
    pending_.reset();
    command_.reset();
    world_.reset();
    before_orders_.reset();
    pause_ = {};
    paused_ = false;
    seen_ = false;
    notice_ = {};
}

}  // namespace pat::spike
