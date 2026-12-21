#include "relation_dialog.hpp"

#include "pat/game/relations_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/ui/character_window.hpp"
#include "pat/ui/house_council_window.hpp"
#include "pat/sim/world.hpp"

#include <utility>

namespace pat::spike {

RelationDialog::RelationDialog(std::unique_ptr<ui::RelationReviewWindow> window,
                               const loc::Localizer& loc,
                               Rules rules,
                               DecisionReview::Latest latest,
                               DecisionReview::Checkpoint checkpoint,
                               SubmitReviewedDecision submit,
                               Closed closed)
    : window_(std::move(window)), loc_(loc), rules_(std::move(rules)), closed_(std::move(closed)),
      review_(std::move(latest), std::move(checkpoint), std::move(submit),
              [this](const sim::World& world) {
                  auto decision = game::relation_decision(loc_, world, actor_, a_, b_, view_.choice, rules_());
                  view_ = std::move(decision.review);
                  return std::move(decision.command);
              },
              [this] { paint(); },
              [this](bool applied) {
                  if (!applied) {
                      close();
                      return;
                  }
                  // Keep the accepted terms on screen until the player dismisses the receipt.
                  view_.committed = true;
                  view_.result = game::relation_receipt(loc_, view_);
                  paint();
              }) {
    window_->set_select_handler([this](ui::RelationChoice choice) {
        if (visible() && !view_.committed && !review_.busy()) {
            view_.choice = choice;
            review_.reselect();
        }
    });
    window_->set_confirm_handler([this] { review_.confirm(); });
    window_->set_close_handler([this] {
        if (!review_.busy())
            close();
    });
}

bool RelationDialog::open(ui::FamilyId a, ui::FamilyId b) {
    if (visible() || !a.valid() || a == b || !rules_)
        return false;
    auto world = review_.latest();
    if (!world || !world->dynasty_mode())
        return false;
    const auto actor = world->game().setup.player;
    if (!world->exists(actor) || !sim::game::is_player(*world, actor))
        return false;
    actor_ = actor;
    a_ = a;
    b_ = b;
    view_.choice.action = b.valid() ? ui::RelationAction::Soften : ui::RelationAction::Gift;
    review_.start(std::move(world));
    window_->show();
    return true;
}

bool RelationDialog::visible() const {
    return window_->visible();
}

void RelationDialog::connect(ui::CharacterWindow& card, ui::HouseCouncilWindow& book, Open open) {
    card.set_gift_handler([open](ui::FamilyId recipient) { open(recipient, {}, false); });
    card.set_mediation_handler([open](ui::FamilyId a, ui::FamilyId b) { open(a, b, false); });
    book.set_mediation_handler([open](ui::FamilyId a, ui::FamilyId b) { open(a, b, true); });
    card.set_relation_tip_handler([this](ui::FamilyId a, ui::FamilyId b)
                                      -> std::optional<ui::RelationTooltipView> {
        const auto snapshot = review_.latest();
        if (!snapshot || !snapshot->dynasty_mode())
            return std::nullopt;
        return game::relation_tooltip_view(loc_, *snapshot, snapshot->game().setup.player,
                                           sim::CharacterId{a.value()}, sim::CharacterId{b.value()}, rules_());
    });
    book.set_mediation_preview_handler([this](ui::FamilyId a, ui::FamilyId b) {
        const auto snapshot = review_.latest();
        if (!snapshot || !snapshot->dynasty_mode())
            return ui::MediationPreview{};
        const auto actor = snapshot->game().setup.player;
        const auto content = rules_();
        auto money = game::relation_decision(loc_, *snapshot, actor, a, b, {}, content);
        if (!money.review.mediation.allowed) {
            auto influence = game::relation_decision(
                loc_, *snapshot, actor, a, b, {ui::RelationAction::Soften, ui::RelationPayment::Influence}, content);
            if (influence.review.mediation.allowed)
                return std::move(influence.review.mediation);
        }
        return std::move(money.review.mediation);
    });
}

void RelationDialog::update_card(ui::CharacterWindow& card, const DecisionReview::Snapshot& snapshot,
                                 sim::CharacterId character) {
    if (!snapshot || !snapshot->dynasty_mode() || !snapshot->is_alive(character)) {
        card.clear_relations();
        card_version_.reset();
        return;
    }
    if (card_version_.lock() == snapshot && card_character_ == character)
        return;

    card_version_ = snapshot;
    card_character_ = character;
    const auto actor = snapshot->game().setup.player;
    const auto rules = rules_();
    auto rows = game::relation_rows_view(loc_, *snapshot, actor, character, rules);
    auto gift = game::relation_decision(loc_, *snapshot, actor, game::family_id(*snapshot, character), {},
                                        {ui::RelationAction::Gift}, rules);
    auto& review = gift.review;
    auto& entry = !review.gift.allowed && review.alternate_gift && review.alternate_gift->allowed
                      ? *review.alternate_gift
                      : review.gift;
    card.set_relations(std::move(rows), std::move(entry));
}

void RelationDialog::update_book(ui::HouseCouncilWindow& book, const DecisionReview::Snapshot& snapshot,
                                 sim::DynastyId dynasty) {
    if (!snapshot || !snapshot->dynasty_mode() || !snapshot->exists(dynasty)) {
        book.clear_conflicts();
        return;
    }
    book.set_conflicts(game::house_conflicts_view(loc_, *snapshot, dynasty, rules_()));
}

void RelationDialog::paint() {
    auto snapshot = view_;
    snapshot.ready = review_.ready();
    snapshot.busy = review_.busy();
    if (!snapshot.committed && !snapshot.busy && !review_.message().empty())
        snapshot.result = loc_.format(review_.message());
    window_->set_snapshot(snapshot);
}

void RelationDialog::update() {
    if (visible())
        review_.update();
}

void RelationDialog::frame_presented() {
    if (visible())
        review_.frame_presented();
}

void RelationDialog::reset() {
    review_.reset();
    window_->hide();
    card_version_.reset();
    actor_ = {};
    a_ = {};
    b_ = {};
    view_ = {};
}

void RelationDialog::close() {
    reset();
    if (closed_)
        closed_();
}

}  // namespace pat::spike
