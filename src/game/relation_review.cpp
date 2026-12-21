#include "pat/game/relation_review.hpp"

#include "pat/game/relations_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/relations_rules.hpp"

#include <string_view>
#include <utility>

namespace pat::game {
namespace {

using loc::Arg;
using ui::RelationAction;

void deny(const loc::Localizer& loc, ui::RelationReview& review, std::string_view key) {
    ui::RelationDenialView reason{0, std::string(key), loc.format(key)};
    if (review.choice.action == RelationAction::Gift) {
        review.gift.denials.push_back(std::move(reason));
    } else {
        review.row.denials.push_back(reason);
        review.mediation.denials.push_back(std::move(reason));
    }
}

bool in_house(const sim::World& world, sim::DynastyId actor, sim::CharacterId character) {
    return world.is_alive(character) && world.characters().dynasty[character.index()] == actor;
}

std::int64_t minimum_gift(const sim::CommandContent& content) {
    static const auto default_minimum = sim::RelationsRules::defaults().gift.min_kop;
    return content.relations == nullptr ? default_minimum : content.relations->gift.min_kop;
}

}  // namespace

RelationDecision relation_decision(const loc::Localizer& loc,
                                   const sim::World& world,
                                   sim::DynastyId actor,
                                   ui::FamilyId a,
                                   ui::FamilyId b,
                                   ui::RelationChoice choice,
                                   const sim::CommandContent& content,
                                   const core::StringInterner* names) {
    RelationDecision result;
    auto& review = result.review;
    review.choice = choice;
    review.ready = true;
    const sim::CharacterId first{a.value()};
    const sim::CharacterId second{b.value()};
    const bool gift = choice.action == RelationAction::Gift;
    review.name_a = character_display_name(world, first, names);
    if (gift) {
        review.gift.pay = choice.pay;
        review.gift.recipient = family_id(world, first);
        if (choice.pay == ui::RelationPayment::Money) {
            review.min_gift = minimum_gift(content);
            if (choice.amount == 0) {
                review.choice.amount = review.min_gift;
            }
        }
        review.gift.amount = review.choice.amount;
    } else {
        review.mediation.pay = choice.pay;
        review.name_b = character_display_name(world, second, names);
    }

    if (!world.dynasty_mode()) {
        deny(loc, review, "relations.denial.not_dynasty_mode");
        return result;
    }
    if (!world.exists(actor) || !sim::game::is_player(world, actor)) {
        deny(loc, review, "relations.decision.not_player");
        return result;
    }
    review.treasury_kop = world.treasury(sim::economy::AccountRef::of(actor));
    review.influence_x100 = world.influence_x100(actor);
    if (!gift && in_house(world, actor, first) && in_house(world, actor, second)) {
        if (auto row = relation_pair_view(loc, world, first, second, names)) {
            review.row = std::move(*row);
        }
    }
    if (!world.economy_present()) {
        deny(loc, review, "relations.decision.economy_unavailable");
        return result;
    }
    if (choice.pay != ui::RelationPayment::Money) {
        deny(loc, review, "relations.decision.money_only");
        return result;
    }
    if (gift) {
        if (b.valid()) {
            deny(loc, review, "relations.decision.invalid_choice");
            return result;
        }
        const sim::cmd::GiftToMember payload{first, sim::FeudPayment::Money, review.choice.amount};
        review.gift = gift_preview(loc, world, actor, payload, content);
        review.head_name = character_display_name(world, sim::CharacterId{review.gift.head.value()}, names);
        review.enemy_name = character_display_name(world, sim::CharacterId{review.gift.enemy.value()}, names);
        if (review.gift.allowed) {
            result.command = sim::Command{actor, payload};
        }
        return result;
    }
    if (choice.action != RelationAction::Soften && choice.action != RelationAction::Reconcile) {
        deny(loc, review, "relations.decision.invalid_choice");
        return result;
    }

    const auto mode = choice.action == RelationAction::Soften ? sim::FeudMediationMode::Soften
                                                              : sim::FeudMediationMode::Reconcile;
    const sim::cmd::MediateFeud payload{first, second, mode, sim::FeudPayment::Money};
    review.mediation = mediation_preview(loc, world, actor, payload, content);
    review.head_name = character_display_name(world, sim::CharacterId{review.mediation.head.value()}, names);
    review.row.can_mediate = review.mediation.allowed;
    review.row.denials = review.mediation.denials;
    if (review.mediation.allowed) {
        result.command = sim::Command{actor, payload};
    }
    return result;
}

std::string relation_receipt(const loc::Localizer& loc, const ui::RelationReview& accepted) {
    switch (accepted.choice.action) {
        case RelationAction::Gift:
            if (accepted.gift.allowed) {
                return loc.format("relations.decision.gift_receipt",
                                  {Arg("recipient", accepted.name_a),
                                   Arg("amount", format_money(loc, accepted.gift.cost_kop))});
            }
            break;
        case RelationAction::Soften:
            if (accepted.mediation.allowed) {
                return loc.format("relations.decision.soften_receipt",
                                  {Arg("a", accepted.name_a), Arg("b", accepted.name_b)});
            }
            break;
        case RelationAction::Reconcile:
            if (accepted.mediation.allowed) {
                return loc.format("relations.decision.reconcile_receipt",
                                  {Arg("a", accepted.name_a), Arg("b", accepted.name_b)});
            }
            break;
    }
    return {};
}

}  // namespace pat::game
