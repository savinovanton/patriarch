#include "council_dialog.hpp"

#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <chrono>
#include <utility>

namespace pat::spike {

CouncilDialog::CouncilDialog(std::unique_ptr<ui::CouncilReviewWindow> window,
                             const loc::Localizer& loc,
                             const sim::SuccessionRules& rules,
                             Latest latest,
                             Checkpoint checkpoint,
                             SubmitDecision submit,
                             Closed closed)
    : window_(std::move(window)), loc_(loc), rules_(rules), latest_(std::move(latest)),
      checkpoint_(std::move(checkpoint)), submit_(std::move(submit)), closed_(std::move(closed)) {
    window_->set_select_handler([this](ui::CouncilChoice choice) {
        if (visible() && !decision_.review.pending)
            present(choice, latest_());
    });
    window_->set_confirm_handler([this] { confirm(); });
    window_->set_close_handler([this] {
        if (!decision_.review.pending)
            finish(false);
    });
}

bool CouncilDialog::open(sim::DynastyId dynasty, ui::FamilyId appointee) {
    if (visible() || !latest_ || !checkpoint_ || !submit_)
        return false;
    auto world = latest_();
    if (!world || !world->dynasty_mode() || !world->exists(dynasty) ||
        !sim::game::is_player(*world, dynasty) || world->dynasty_extinct(dynasty) ||
        world->family_dispute(dynasty) || world->family_regency(dynasty))
        return false;
    dynasty_ = dynasty;
    ui::CouncilChoice choice;
    choice.law = static_cast<ui::SuccessionLaw>(world->dynasties().succession_law[dynasty.index()]);
    if (appointee.valid()) {
        choice.action = ui::CouncilAction::Appoint;
        choice.member = appointee;
    }
    pause_ = checkpoint_();
    present(choice, std::move(world));
    window_->show();
    return true;
}

bool CouncilDialog::visible() const {
    return window_->visible();
}

void CouncilDialog::update() {
    if (!visible() || decision_.review.pending)
        return;
    if (!pause_ready_) {
        // A prior modal may have closed while its checkpoint was still in the runner's queue.
        if (!pause_.valid()) {
            pause_ = checkpoint_();
            if (pause_.valid())
                refresh_window();
        }
        if (!pause_.valid() || pause_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;

        Snapshot paused;
        try {
            paused = pause_.get().world;
        } catch (const std::future_error&) {
            // A dropped request leaves the modal cancellable; the next update may get a checkpoint.
        }
        if (!paused) {
            refresh_window();
            return;
        }
        pause_ready_ = true;
        present(decision_.review.choice, std::move(paused));
    }

    auto latest = latest_();
    if (latest != world_)
        present(decision_.review.choice, std::move(latest), "house.council.changed");
}

void CouncilDialog::frame_presented() {
    if (visible() && pause_ready_ && !frame_seen_ && !decision_.review.pending) {
        frame_seen_ = true;
        refresh_window();
    }
}

void CouncilDialog::present(ui::CouncilChoice choice, Snapshot world, std::string_view message) {
    if (!world) {
        finish(false);
        return;
    }
    world_ = std::move(world);
    decision_ = game::council_decision(loc_, *world_, rules_, dynasty_, choice);
    if (!message.empty() && decision_.review.available)
        decision_.review.reason = loc_.format(message);
    frame_seen_ = false;
    refresh_window();
}

void CouncilDialog::refresh_window() {
    auto view = decision_.review;
    view.available = view.available && pause_ready_ && frame_seen_;
    if (!pause_ready_)
        view.reason = loc_.format(pause_.valid() ? "house.council.pause_waiting" : "house.council.pause_unavailable");
    window_->set_snapshot(view);
}

void CouncilDialog::confirm() {
    if (!visible() || !pause_ready_ || !frame_seen_ || !decision_.command || decision_.review.pending)
        return;
    // A final published tick can reach the UI after the pause. Never confirm changed costs
    // or a new candidate on the strength of the previous review.
    auto latest = latest_();
    if (latest != world_) {
        present(decision_.review.choice, std::move(latest), "house.council.changed");
        return;
    }
    const auto token = ++serial_;
    decision_.review.pending = true;
    refresh_window();
    if (!submit_(*decision_.command,
                 [this, token](const sim::RunnerDecision& result) { complete(token, result); })) {
        present(decision_.review.choice, latest_(), "house.council.not_sent");
    }
}

void CouncilDialog::complete(std::uint64_t token, const sim::RunnerDecision& result) {
    if (token != serial_ || !decision_.review.pending)
        return;
    if (result.world && result.outcome == sim::Rejection::None) {
        finish(true);
    } else {
        present(decision_.review.choice, result.world, "house.council.rejected");
    }
}

void CouncilDialog::reset() {
    ++serial_;
    window_->hide();
    world_.reset();
    pause_ = {};
    pause_ready_ = false;
    frame_seen_ = false;
    decision_ = {};
    dynasty_ = {};
}

void CouncilDialog::finish(bool applied) {
    reset();
    if (closed_)
        closed_(applied);
}

}  // namespace pat::spike
