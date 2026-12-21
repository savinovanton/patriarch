#include "council_dialog.hpp"

#include "pat/sim/game/query.hpp"
#include "pat/sim/world.hpp"

#include <utility>

namespace pat::spike {

CouncilDialog::CouncilDialog(std::unique_ptr<ui::CouncilReviewWindow> window,
                             const loc::Localizer& loc,
                             const sim::SuccessionRules& rules,
                             Latest latest,
                             Checkpoint checkpoint,
                             SubmitReviewedDecision submit,
                             Closed closed)
    : window_(std::move(window)), loc_(loc), rules_(rules), closed_(std::move(closed)),
      review_(std::move(latest), std::move(checkpoint), std::move(submit),
              [this](const sim::World& world) {
                  auto decision = game::council_decision(loc_, world, rules_, dynasty_, view_.choice);
                  view_ = std::move(decision.review);
                  return std::move(decision.command);
              },
              [this] { refresh_window(); },
              [this](bool applied) { finish(applied); }) {
    window_->set_select_handler([this](ui::CouncilChoice choice) {
        if (visible() && !review_.busy()) {
            view_.choice = choice;
            review_.reselect();
        }
    });
    window_->set_confirm_handler([this] { review_.confirm(); });
    window_->set_close_handler([this] {
        if (!review_.busy())
            finish(false);
    });
}

bool CouncilDialog::open(sim::DynastyId dynasty, ui::FamilyId appointee) {
    if (visible())
        return false;
    auto world = review_.latest();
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
    view_.choice = choice;
    review_.start(std::move(world));
    window_->show();
    return true;
}

bool CouncilDialog::visible() const {
    return window_->visible();
}

void CouncilDialog::update() {
    if (visible())
        review_.update();
}

void CouncilDialog::frame_presented() {
    if (visible())
        review_.frame_presented();
}

void CouncilDialog::refresh_window() {
    auto view = view_;
    if (!review_.message().empty() && view.available)
        view.reason = loc_.format(review_.message());
    view.pending = review_.busy();
    view.available = view.available && review_.ready();
    window_->set_snapshot(view);
}

void CouncilDialog::reset() {
    review_.reset();
    window_->hide();
    view_ = {};
    dynasty_ = {};
}

void CouncilDialog::finish(bool applied) {
    reset();
    if (closed_)
        closed_(applied);
}

}  // namespace pat::spike
