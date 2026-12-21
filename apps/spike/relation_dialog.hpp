#pragma once

#include "pat/game/relation_review.hpp"
#include "pat/ui/relation_review_window.hpp"

#include <functional>
#include <memory>

#include "decision_review.hpp"

namespace pat::ui {
class CharacterWindow;
class HouseCouncilWindow;
}

namespace pat::spike {

class RelationDialog {
public:
    using Rules = std::function<sim::CommandContent()>;
    using Closed = std::function<void()>;

    RelationDialog(std::unique_ptr<ui::RelationReviewWindow> window,
                   const loc::Localizer& loc,
                   Rules rules,
                   DecisionReview::Latest latest,
                   DecisionReview::Checkpoint checkpoint,
                   SubmitReviewedDecision submit,
                   Closed closed);
    RelationDialog(const RelationDialog&) = delete;
    RelationDialog& operator=(const RelationDialog&) = delete;

    /// A single member receives a gift. Two members request mediation.
    [[nodiscard]] bool open(ui::FamilyId a, ui::FamilyId b = {});
    [[nodiscard]] bool visible() const;

    using Open = std::function<void(ui::FamilyId a, ui::FamilyId b, bool from_book)>;
    void connect(ui::CharacterWindow& card, ui::HouseCouncilWindow& book, Open open);
    void update_card(ui::CharacterWindow& card, const DecisionReview::Snapshot& snapshot,
                     sim::CharacterId character);
    void update_book(ui::HouseCouncilWindow& book, const DecisionReview::Snapshot& snapshot,
                     sim::DynastyId dynasty);
    void update();
    void frame_presented();
    void reset();

private:
    void paint();
    void close();

    std::unique_ptr<ui::RelationReviewWindow> window_;
    const loc::Localizer& loc_;
    Rules rules_;
    Closed closed_;
    sim::DynastyId actor_;
    ui::FamilyId a_;
    ui::FamilyId b_;
    ui::RelationReview view_;
    DecisionReview review_;
    std::weak_ptr<const sim::World> card_version_;
    sim::CharacterId card_character_;
};

}  // namespace pat::spike
