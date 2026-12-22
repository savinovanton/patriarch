#pragma once

#include "pat/game/council_review.hpp"
#include "pat/ui/council_review_window.hpp"

#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string_view>

#include "decision_submit.hpp"

namespace pat::spike {

/// The book remains with its original house until the command result returns.
class CouncilDialog {
public:
    using Snapshot = std::shared_ptr<const sim::World>;
    using Latest = std::function<Snapshot()>;
    using Checkpoint = std::function<std::future<sim::RunnerCheckpoint>()>;
    using Closed = std::function<void(bool applied)>;

    CouncilDialog(std::unique_ptr<ui::CouncilReviewWindow> window,
                  const loc::Localizer& loc,
                  const sim::SuccessionRules& rules,
                  Latest latest,
                  Checkpoint checkpoint,
                  SubmitDecision submit,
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
    void present(ui::CouncilChoice choice, Snapshot world, std::string_view message = {});
    void refresh_window();
    void confirm();
    void complete(std::uint64_t token, const sim::RunnerDecision& result);
    void finish(bool applied);

    std::unique_ptr<ui::CouncilReviewWindow> window_;
    const loc::Localizer& loc_;
    const sim::SuccessionRules& rules_;
    Latest latest_;
    Checkpoint checkpoint_;
    SubmitDecision submit_;
    Closed closed_;
    std::future<sim::RunnerCheckpoint> pause_;
    Snapshot world_;
    sim::DynastyId dynasty_;
    game::CouncilDecision decision_;
    std::uint64_t serial_ = 0;
    bool pause_ready_ = false;
    bool frame_seen_ = false;
};

}  // namespace pat::spike
