#include "pat/core/string_interner.hpp"
#include "pat/game/relation_review.hpp"
#include "pat/sim/relations_commands.hpp"
#include "pat/sim/relations_rules.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace bridge = pat::game;
using ui::RelationAction;
using ui::RelationChoice;
using ui::RelationPayment;

constexpr auto points(int value) {
    return core::Fixed32::from_int(value);
}

ui::FamilyId view_id(CharacterId id) {
    return ui::FamilyId{id.value()};
}

struct House {
    World world{Date::from_ymd(1703, 5, 20), 757};
    core::StringInterner names;
    DynastyId player;
    CharacterId head;
    CharacterId ivan;
    CharacterId peter;

    explicit House(bool start = true) {
        REQUIRE(world.enable_dynasty_mode());
        player = world.create_dynasty({});
        head = person(player, "Михаил");
        ivan = person(player, "Иван");
        peter = person(player, "Пётр");
        REQUIRE(world.set_dynasty_head(player, head));
        if (start) {
            test::start_game(world, player);
        }
    }

    CharacterId person(DynastyId dynasty, std::string_view name) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.name = names.intern(name);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    economy::AccountRef account() const { return economy::AccountRef::of(player); }

    void enable_funds(std::int64_t amount = 100'000) {
        REQUIRE(world.enable_economy(player));
        REQUIRE(world.set_initial_treasury(account(), amount));
    }

    void establish_conflict() {
        REQUIRE(world.add_opinion(ivan, peter, points(-48), 42));
        REQUIRE(world.add_opinion(peter, ivan, points(-41), 45));
        REQUIRE(world.set_feud_level(ivan, peter, FeudLevel::Rivalry, world.today()));
        REQUIRE(world.set_feud_level(peter, ivan, FeudLevel::Cooling, world.today()));
    }

    bridge::RelationDecision decide(RelationChoice choice,
                                    ui::FamilyId a,
                                    ui::FamilyId b = {},
                                    const CommandContent& content = {}) const {
        const auto hash = world.compute_hash();
        auto result =
            bridge::relation_decision(test::ui_localizer(), world, player, a, b, choice, content, &names);
        CHECK(world.compute_hash() == hash);
        CHECK(result.review.ready);
        CHECK_FALSE(result.review.payment_choice);
        return result;
    }
};

}  // namespace

TEST_CASE("relation review bridge: opening a gift uses the active minimum and its exact command effects") {
    House house;
    house.enable_funds();
    house.establish_conflict();
    auto rules = RelationsRules::defaults();
    CommandContent content;
    SUBCASE("standard rules without explicit content") {}
    SUBCASE("custom gift minimum") {
        rules.gift.min_kop = 1575;
        content.relations = &rules;
    }

    const auto minimum = rules.gift.min_kop;
    const auto decision = house.decide({RelationAction::Gift}, view_id(house.ivan), {}, content);
    const auto& review = decision.review;
    REQUIRE(decision.command);
    CHECK(decision.command->actor == house.player);
    const auto* payload = std::get_if<cmd::GiftToMember>(&decision.command->payload);
    REQUIRE(payload);
    CHECK(*payload == cmd::GiftToMember{house.ivan, FeudPayment::Money, minimum});
    CHECK(review.choice.amount == minimum);
    CHECK(review.min_gift == minimum);
    CHECK(review.name_a == "Иван");
    CHECK(review.head_name == "Михаил");
    CHECK(review.enemy_name == "Пётр");
    CHECK(review.treasury_kop == house.world.treasury(house.account()));
    CHECK(review.gift.cost_kop == minimum);
    const auto before_head = house.world.get_opinion(house.ivan, house.head);
    const auto before_enemy = house.world.get_opinion(house.ivan, house.peter);
    REQUIRE(validate(house.world, *decision.command, content));
    apply(house.world, *decision.command, content);
    CHECK(review.treasury_kop - house.world.treasury(house.account()) == review.gift.cost_kop);
    CHECK(house.world.get_opinion(house.ivan, house.head) - before_head == review.gift.delta_head);
    CHECK(house.world.get_opinion(house.ivan, house.peter) - before_enemy == review.gift.delta_enemy);
    const auto receipt = bridge::relation_receipt(test::ui_localizer(), review);
    CHECK(receipt.find(review.name_a) != std::string::npos);
}

TEST_CASE(
    "relation review bridge: mediation preserves the selected direction and forecasts the applied effects") {
    House house;
    house.enable_funds();
    house.establish_conflict();
    RelationAction action = RelationAction::Soften;
    SUBCASE("soften") {}
    SUBCASE("reconcile") {
        action = RelationAction::Reconcile;
    }

    const auto decision = house.decide({action}, view_id(house.peter), view_id(house.ivan));
    const auto& review = decision.review;
    REQUIRE(decision.command);
    REQUIRE(review.mediation.allowed);
    CHECK(review.row.can_mediate);
    CHECK(review.row.opinion == points(-41));
    CHECK(review.row.reverse_opinion == points(-48));
    CHECK(review.row.level == ui::RelationLevel::Cooling);
    CHECK(review.row.reverse_level == ui::RelationLevel::Rivalry);
    REQUIRE(review.row.sources.size() == 1);
    CHECK(review.row.sources.front().reason == 45);
    CHECK_FALSE(review.mediation.explanation.terms.empty());
    CHECK(review.head_name == "Михаил");
    const auto* payload = std::get_if<cmd::MediateFeud>(&decision.command->payload);
    REQUIRE(payload);
    const auto reconcile = action == RelationAction::Reconcile;
    CHECK(*payload == cmd::MediateFeud{house.peter,
                                       house.ivan,
                                       reconcile ? FeudMediationMode::Reconcile : FeudMediationMode::Soften,
                                       FeudPayment::Money});
    const auto old_unity = house.world.dynasties().unity[house.player.index()];
    REQUIRE(validate(house.world, *decision.command));
    apply(house.world, *decision.command);
    CHECK(review.treasury_kop - house.world.treasury(house.account()) == review.mediation.cost_kop);
    CHECK(house.world.get_opinion(house.peter, house.ivan) - review.row.opinion == review.mediation.delta_ab);
    CHECK(house.world.get_opinion(house.ivan, house.peter) - review.row.reverse_opinion ==
          review.mediation.delta_ba);
    CHECK(house.world.dynasties().unity[house.player.index()] - old_unity == review.mediation.unity_delta);
    const auto* pair = house.world.feud_pair(house.peter, house.ivan);
    REQUIRE(pair);
    CHECK(review.mediation.cooldown_until.days == pair->mediation_ready.days());
    CHECK(review.mediation.truce_until.days.has_value() == reconcile);
    if (reconcile) {
        CHECK(review.mediation.truce_until.days == pair->truce_until.days());
    } else {
        CHECK(pair->truce_until == kNoDate);
    }
    const auto receipt = bridge::relation_receipt(test::ui_localizer(), review);
    CHECK(receipt.find(review.name_a) != std::string::npos);
    CHECK(receipt.find(review.name_b) != std::string::npos);
}

TEST_CASE("relation review bridge: denied decisions only expose the actual refusal") {
    House house;
    house.enable_funds(50);
    house.establish_conflict();
    const auto& loc = test::ui_localizer();
    const auto gift = RelationChoice{RelationAction::Gift};
    SUBCASE("denial and shortfall come from the standard gift validator") {
        const auto denied = house.decide(gift, view_id(house.ivan));
        CHECK_FALSE(denied.command);
        CHECK_FALSE(denied.review.gift.allowed);
        const cmd::GiftToMember payload{house.ivan, FeudPayment::Money, denied.review.min_gift};
        const auto expected = preview_gift(house.world, house.player, payload);
        CHECK(denied.review.gift.money_shortfall == expected.money_shortfall);
        REQUIRE(denied.review.gift.denials.size() == 1);
        CHECK(denied.review.gift.denials.front().key == "relations.denial.not_enough_money");
        CHECK(bridge::relation_receipt(loc, denied.review).empty());
    }
    SUBCASE("negative gifts are not replaced with the minimum") {
        const auto denied =
            house.decide({RelationAction::Gift, RelationPayment::Money, -1}, view_id(house.ivan));
        CHECK_FALSE(denied.command);
        CHECK(denied.review.choice.amount == -1);
        REQUIRE(denied.review.gift.denials.size() == 1);
        CHECK(denied.review.gift.denials.front().key == "relations.denial.amount_too_small");
    }
    SUBCASE("influence does not make an otherwise blocked choice available") {
        REQUIRE(house.world.add_influence(house.player, 10'000, InfluenceReason::Start) == 10'000);
        const auto denied = house.decide(
            {RelationAction::Soften, RelationPayment::Influence}, view_id(house.ivan), view_id(house.peter));
        CHECK_FALSE(denied.command);
        CHECK_FALSE(denied.review.row.can_mediate);
        REQUIRE(denied.review.mediation.denials.size() == 1);
        CHECK(denied.review.mediation.denials.front().key == "relations.decision.money_only");
    }
    SUBCASE("the player cannot issue a command for another house") {
        const auto other = house.world.create_dynasty({});
        const auto member = house.person(other, "Анна");
        const auto wrong_actor =
            bridge::relation_decision(loc, house.world, other, view_id(member), {}, gift);
        CHECK_FALSE(wrong_actor.command);
        REQUIRE(wrong_actor.review.gift.denials.size() == 1);
        CHECK(wrong_actor.review.gift.denials.front().key == "relations.decision.not_player");
        const auto wrong_recipient = house.decide(gift, view_id(member));
        CHECK_FALSE(wrong_recipient.command);
        REQUIRE(wrong_recipient.review.gift.denials.size() == 1);
        CHECK(wrong_recipient.review.gift.denials.front().key == "relations.denial.not_member");
    }
    SUBCASE("an unknown selection stays unknown") {
        const auto missing =
            house.decide({RelationAction::Reconcile}, view_id(house.ivan), ui::FamilyId{100'000});
        CHECK_FALSE(missing.command);
        CHECK(missing.review.name_b.empty());
        CHECK_FALSE(missing.review.row.target.valid());
        CHECK_FALSE(missing.review.row.can_mediate);
        REQUIRE(missing.review.mediation.denials.size() == 1);
        CHECK(missing.review.mediation.denials.front().key == "relations.denial.not_member");
    }
}

TEST_CASE("relation review bridge: missing treasury and missing player refuse safely") {
    const auto gift = RelationChoice{RelationAction::Gift};
    SUBCASE("the player's world has no economy") {
        House house;
        const auto denied = house.decide(gift, view_id(house.ivan));
        CHECK_FALSE(denied.command);
        REQUIRE(denied.review.gift.denials.size() == 1);
        CHECK(denied.review.gift.denials.front().key == "relations.decision.economy_unavailable");
    }
    SUBCASE("an observer world has no player") {
        House house(false);
        house.enable_funds();
        const auto denied = house.decide(gift, view_id(house.ivan));
        CHECK_FALSE(denied.command);
        REQUIRE(denied.review.gift.denials.size() == 1);
        CHECK(denied.review.gift.denials.front().key == "relations.decision.not_player");
    }
}
