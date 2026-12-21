#pragma once

#include "pat/game/council_review.hpp"
#include "pat/ui/council_review_window.hpp"

#include <functional>
#include <memory>

#include "decision_review.hpp"

namespace pat::spike {

/// The book remains with its original house until the command result returns.
class CouncilDialog {
public:
    using Snapshot = DecisionReview::Snapshot;
    using Latest = DecisionReview::Latest;
    using Checkpoint = DecisionReview::Checkpoint;
    using Closed = std::function<void(bool applied)>;

    CouncilDialog(std::unique_ptr<ui::CouncilReviewWindow> window,
                  const loc::Localizer& loc,
                  const sim::SuccessionRules& rules,
                  Latest latest,
                  Checkpoint checkpoint,
                  SubmitReviewedDecision submit,
                  Closed closed);

    CouncilDialog(const CouncilDialog&) = delete;
    CouncilDialog& operator=(const CouncilDialog&) = delete;

    [[nodiscard]] bool open(sim::DynastyId dynasty, ui::FamilyId appointee = {});
    [[nodiscard]] bool visible() const;
    /// Poll the pause boundary and refresh the exact choice when the published world changes.
    void update();
    /// Called once the current review has actually been drawn.
    void frame_presented();
    /// Loading a saved game or leaving the session invalidates all pending callbacks.
    void reset();

private:
    void refresh_window();
    void finish(bool applied);

    std::unique_ptr<ui::CouncilReviewWindow> window_;
    const loc::Localizer& loc_;
    const sim::SuccessionRules& rules_;
    Closed closed_;
    sim::DynastyId dynasty_;
    ui::CouncilReview view_;
    DecisionReview review_;
};

}  // namespace pat::spike
