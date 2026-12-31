#pragma once

#include "pat/game/treasury_orders.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string_view>

#include "decision_review.hpp"

namespace pat::spike {

/// Owns the house ledger and its orders. Only a price sheet can submit an
/// order, using the exact simulation boundary the player has reviewed.
class TreasuryWindows {
public:
    using Snapshot = DecisionReview::Snapshot;
    struct Hooks {
        std::function<game::TreasuryPreview(const sim::World&, ui::TreasurySelection)> preview;
        DecisionReview::Latest latest;
        DecisionReview::Checkpoint checkpoint;
        SubmitReviewedDecision submit;
        std::function<void()> leave;
    };

    [[nodiscard]] static core::Result<std::unique_ptr<TreasuryWindows>>
    create(engine::UiContext&, const std::filesystem::path&, const loc::Localizer&, Hooks);
    [[nodiscard]] bool open(const Snapshot&, ui::TreasurySelection selection = {});
    [[nodiscard]] bool visible() const;
    [[nodiscard]] bool reviewing() const;
    void publish(const Snapshot&);
    void frame_presented();
    void reset();

private:
    TreasuryWindows(const loc::Localizer&, Hooks, std::unique_ptr<ui::TreasuryWindow>);
    void navigate(ui::TreasuryLink);
    void present(const Snapshot&, ui::TreasurySelection, std::string_view receipt = {});
    void paint_quote();
    void finished(bool accepted);
    void leave();

    const loc::Localizer& strings_;
    Hooks hooks_;
    std::unique_ptr<ui::TreasuryWindow> window_;
    Snapshot shown_;
    ui::TreasuryView view_;
    DecisionReview review_;
};
}  // namespace pat::spike
