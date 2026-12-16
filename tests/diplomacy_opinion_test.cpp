#include "pat/sim/diplomacy/opinion.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <doctest/doctest.h>

#include "marriage_test_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::diplomacy;
using pat::core::Fixed32;

namespace {

void check_term(const economy::Breakdown& explanation, std::uint16_t code, int points) {
    const auto index = explanation.find(code);
    REQUIRE(index != economy::kNoNode);
    CHECK(explanation.node(index).value == Fixed32::from_int(points).raw());
}

}  // namespace

TEST_CASE("diplomacy opinion: directed heads, additive explanation and symmetric active treaties") {
    pat::test::marriage::Scene scene;
    World& world = scene.world;
    const auto a = scene.groom_house;
    const auto b = scene.bride_house;
    REQUIRE(world.enable_diplomacy(0));
    REQUIRE(world.set_dynasty_head(a, scene.groom));
    REQUIRE(world.set_dynasty_head(b, scene.bride));
    const auto relative = scene.person(a, Sex::Male);

    REQUIRE(world.add_opinion(relative, scene.bride, Fixed32::from_int(20), kOpinionReasonKindred));
    REQUIRE(world.add_opinion(scene.groom, scene.bride, Fixed32::from_ratio(27, 2), kOpinionReasonKindred));
    REQUIRE(world.add_opinion(scene.bride, scene.groom, Fixed32::from_ratio(-27, 2), kOpinionReasonKindred));

    const auto rules = DiplomacyRules::defaults();
    CHECK(world.find_relation(a, b) == nullptr);
    CHECK(relation_opinion(world, rules, a, b) == 17);
    CHECK(relation_opinion(world, rules, b, a) == 11);
    CHECK_FALSE(has_active_treaty(world, a, b));

    RelationMod gift;
    gift.a = a;
    gift.b = b;
    gift.reason = static_cast<std::uint16_t>(RelationReason::Gift);
    gift.initial = 6;
    gift.months_total = 12;
    gift.months_left = 12;
    gift.since = world.today();
    REQUIRE(world.set_relation_mod(gift));

    TreatyRow alliance;
    alliance.a = b;
    alliance.b = a;
    alliance.start = world.today();
    alliance.end = world.today() + 1;
    REQUIRE(world.add_treaty(alliance).has_value());
    CHECK(has_active_treaty(world, a, b));
    CHECK(has_active_treaty(world, b, a));
    CHECK_FALSE(has_active_treaty(world, a, scene.third_house));

    economy::Breakdown explanation;
    CHECK(relation_opinion(world, rules, a, b, &explanation) == 48);
    CHECK(relation_opinion(world, rules, a, b) == 48);
    CHECK(relation_opinion(world, rules, b, a) == 36);
    CHECK(explanation.is_consistent());
    CHECK(explanation.root().unit == economy::Unit::Points);
    check_term(explanation, opinion_term::kOpinion, 48);
    check_term(explanation, opinion_term::kKin, 14);
    check_term(explanation, opinion_term::kHead, 3);
    check_term(explanation, opinion_term::kFaith, 0);
    check_term(explanation, opinion_term::kModifiers, 6);
    check_term(explanation, opinion_term::kFirstModifier, 6);
    check_term(explanation, opinion_term::kTreaties, 25);
    check_term(explanation, opinion_term::kFirstTreaty, 25);

    RelationMod denounced = gift;
    denounced.reason = static_cast<std::uint16_t>(RelationReason::Denounced);
    denounced.initial = -15;
    denounced.months_total = 36;
    denounced.months_left = 28;
    REQUIRE(world.set_relation_mod(denounced));
    CHECK(relation_opinion(world, rules, a, b, &explanation) == 37);
    CHECK(explanation.is_consistent());
    check_term(explanation, opinion_term::kFirstModifier + 1, -11);

    gift.initial = 100;
    REQUIRE(world.set_relation_mod(gift));
    CHECK(relation_opinion(world, rules, a, b, &explanation) == 100);
    CHECK(explanation.is_consistent());
    check_term(explanation, opinion_term::kOpinionClamp, -31);

    (void)world.advance_day();
    REQUIRE(world.find_treaty_between(a, b, TreatyKind::Alliance) != nullptr);
    CHECK_FALSE(has_active_treaty(world, a, b));
    CHECK(relation_opinion(world, rules, b, a) == 11);
}

TEST_CASE("diplomacy opinion: only the official head contributes to head opinion") {
    pat::test::marriage::Scene scene;
    World& world = scene.world;
    const auto a = scene.groom_house;
    const auto b = scene.bride_house;
    const auto ward = scene.person(a, Sex::Male, Date::from_ymd(1695, 1, 1));
    REQUIRE(world.set_dynasty_head(b, scene.bride));
    REQUIRE(world.add_opinion(ward, scene.bride, Fixed32::from_int(20), kOpinionReasonKindred));
    REQUIRE(world.add_opinion(scene.groom, scene.bride, Fixed32::from_int(60), kOpinionReasonKindred));

    const auto rules = DiplomacyRules::defaults();
    economy::Breakdown explanation;

    SUBCASE("a council regent acts for the ward") {
        REQUIRE(world.set_dynasty_head(a, ward));
        family::Regency regency;
        regency.dynasty = a;
        regency.ward = ward;
        regency.regent = scene.groom;
        regency.kind = family::RegencyKind::Council;
        regency.started = world.today();
        REQUIRE(world.set_family_regency(regency));

        (void)relation_opinion(world, rules, a, b, &explanation);
        check_term(explanation, opinion_term::kHead, 6);
    }

    SUBCASE("a caretaker acts while the position is vacant") {
        const auto predecessor = scene.person(a, Sex::Male);
        REQUIRE(world.die(predecessor, CauseOfDeath::Illness));
        family::Dispute dispute;
        dispute.dynasty = a;
        dispute.predecessor = predecessor;
        dispute.opened = world.today();
        dispute.resolve_by = world.today() + 90;
        dispute.claimants_n = 2;
        dispute.claimants[0] = {scene.groom, 30};
        dispute.claimants[1] = {ward, 20};
        REQUIRE(world.set_family_dispute(dispute));

        (void)relation_opinion(world, rules, a, b, &explanation);
        check_term(explanation, opinion_term::kHead, 0);
    }
}

TEST_CASE("diplomacy opinion: feud reads the row flag and falls back to live opinion without a row") {
    pat::test::marriage::Scene scene;
    World& world = scene.world;
    const auto a = scene.groom_house;
    const auto b = scene.bride_house;
    REQUIRE(world.enable_diplomacy(0));
    REQUIRE(world.add_opinion(scene.groom, scene.bride, Fixed32::from_int(-100), kOpinionReasonKindred));

    const auto rules = DiplomacyRules::defaults();
    CHECK(world.find_relation(a, b) == nullptr);
    CHECK(relation_opinion(world, rules, a, b) == -70);
    CHECK(in_feud(world, rules, a, b));

    REQUIRE(world.ensure_relation(a, b));
    CHECK(relation_opinion(world, rules, a, b) == -70);
    CHECK_FALSE(in_feud(world, rules, a, b));
    CHECK(in_feud(world, rules, b, a));

    RelationRow row = *world.find_relation(a, b);
    row.flags = kRelationFeud;
    REQUIRE(world.set_relation(row));
    CHECK(in_feud(world, rules, a, b));
}

TEST_CASE("diplomacy fear: honor and court favor are additive before the clamp") {
    pat::test::marriage::Scene scene;
    World& world = scene.world;
    const auto proposer = scene.groom_house;
    const auto respondent = scene.bride_house;
    world.add_honor(proposer, 300);
    world.add_honor(respondent, 200);
    REQUIRE(world.set_court_favor(court::Favor{.dynasty = proposer, .favor_x100 = 7000}));

    economy::Breakdown explanation;
    CHECK(fear(world, respondent, proposer, &explanation) == 9);
    CHECK(fear(world, proposer, respondent) == -9);
    CHECK(explanation.is_consistent());
    check_term(explanation, opinion_term::kFear, 9);
    check_term(explanation, opinion_term::kHonor, 5);
    check_term(explanation, opinion_term::kFavor, 4);

    world.add_honor(proposer, 400);
    CHECK(fear(world, respondent, proposer, &explanation) == 20);
    CHECK(explanation.is_consistent());
    check_term(explanation, opinion_term::kFearClamp, -9);
}
