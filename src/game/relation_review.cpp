#include "pat/game/relation_review.hpp"

#include "pat/game/relations_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/relations_rules.hpp"

#include <algorithm>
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

std::int64_t minimum_gift(const sim::CommandContent& content, sim::FeudPayment pay) {
    if (pay == sim::FeudPayment::Money) {
        static const auto default_minimum = sim::RelationsRules::defaults().gift.min_kop;
        return content.relations == nullptr ? default_minimum : content.relations->gift.min_kop;
    }
    static const auto default_minimum = sim::InfluenceRules::defaults().gift_min_x100;
    return content.influence == nullptr ? default_minimum : content.influence->gift_min_x100;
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
    const bool money = choice.pay == ui::RelationPayment::Money;
    const auto pay = money ? sim::FeudPayment::Money : sim::FeudPayment::Influence;
    review.name_a = character_display_name(world, first, names);
    if (gift) {
        review.gift.pay = choice.pay;
        review.gift.recipient = family_id(world, first);
        if (money || choice.pay == ui::RelationPayment::Influence) {
            review.min_gift = minimum_gift(content, pay);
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
    const auto account = sim::economy::AccountRef::of(actor);
    review.treasury_available = world.resolve_account(account).has_value();
    review.treasury_kop = world.treasury(account);
    review.influence_x100 = world.influence_x100(actor);
    review.payment_choice = true;
    if (!gift && in_house(world, actor, first) && in_house(world, actor, second)) {
        if (auto row = relation_pair_view(loc, world, first, second, names)) {
            review.row = std::move(*row);
        }
    }
    if (!money && choice.pay != ui::RelationPayment::Influence) {
        deny(loc, review, "relations.decision.invalid_choice");
        return result;
    }
    if (gift) {
        if (b.valid()) {
            deny(loc, review, "relations.decision.invalid_choice");
            return result;
        }
        const sim::cmd::GiftToMember payload{first, pay, review.choice.amount};
        review.gift = gift_preview(loc, world, actor, payload, content);
        const auto alternate_pay = money ? sim::FeudPayment::Influence : sim::FeudPayment::Money;
        const auto alternate_min = minimum_gift(content, alternate_pay);
        // Keep the selected number of minimum-sized steps when choosing a different currency.
        const auto steps =
            std::max<std::int64_t>(1, payload.amount / std::max<std::int64_t>(1, review.min_gift));
        const auto alternate_amount = sim::economy::saturating_mul(steps, alternate_min);
        review.alternate_gift =
            gift_preview(loc, world, actor, {first, alternate_pay, alternate_amount}, content);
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
    const sim::cmd::MediateFeud payload{first, second, mode, pay};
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
                if (accepted.gift.pay == ui::RelationPayment::Influence) {
                    return loc.format(
                        "relations.decision.influence_gift_receipt",
                        {Arg("recipient", accepted.name_a),
                         Arg("amount", format_decimal(loc, accepted.gift.cost_influence_x100, 2))});
                }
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
