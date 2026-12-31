#include "pat/sim/command.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/diplomacy/acceptance.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/traits.hpp"

#include <doctest/doctest.h>

#include "marriage_test_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::diplomacy;

namespace {

struct AcceptanceScene : pat::test::marriage::Scene {
    DiplomacyRules rules = DiplomacyRules::defaults();
    TreatyQuery query;
    CommandContent content;
    TraitCatalog traits;

    AcceptanceScene() {
        REQUIRE(world.enable_diplomacy(0));
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        const auto emperor = person(third_house, Sex::Male);
        REQUIRE(world.set_dynasty_head(third_house, emperor));
        crisis::Realm realm;
        realm.enabled = 1;
        realm.emperor = emperor;
        realm.line_house = realm.throne_house = third_house;
        realm.reign_start = world.today() - 365;
        REQUIRE(world.set_crisis_realm(realm));
        query.terms.months = 60;
        content.traits = &traits;
        query.content = &content;
    }

    void opinion(int value) {
        REQUIRE(world.ensure_relation(bride_house, groom_house));
        RelationMod mod;
        mod.a = bride_house;
        mod.b = groom_house;
        mod.reason = static_cast<std::uint16_t>(RelationReason::Scenario);
        mod.initial = static_cast<std::int16_t>(value);
        mod.months_total = mod.months_left = 12;
        mod.since = world.today();
        REQUIRE(world.set_relation_mod(mod));
    }

    void trust(std::uint8_t value) {
        REQUIRE(world.ensure_relation(bride_house, groom_house));
        auto row = *world.find_relation(bride_house, groom_house);
        row.trust = value;
        REQUIRE(world.set_relation(row));
    }

    void dip_a1() {
        opinion(40);
        trust(60);
        REQUIRE(world.set_crisis_suspicion({groom_house, 3000, 1, world.today()}));
    }

    void trait(std::uint16_t id, const char* key) {
        TraitDef definition;
        definition.id = id;
        definition.key = key;
        traits.definitions.push_back(definition);
        const std::array ids{id};
        REQUIRE(world.set_character_traits(bride, ids));
    }

    TreatyDecision decide(std::uint8_t round = 0, economy::Breakdown* out = nullptr) {
        return evaluate_treaty(
            world, rules, bride_house, groom_house, OfferKind::Alliance, query, round, out);
    }
};

std::int32_t points(const economy::Breakdown& out, std::uint16_t code) {
    const auto index = out.find(code);
    REQUIRE(index != economy::kNoNode);
    return static_cast<std::int32_t>(out.node(index).value / pat::core::Fixed32::one_raw);
}

}  // namespace

TEST_CASE("diplomacy acceptance: DIP-A1 sums seven factors and ranks the stable top three") {
    AcceptanceScene scene;
    scene.dip_a1();
    const auto before = scene.world.compute_hash();
    economy::Breakdown out;
    const auto result = scene.decide(0, &out);
    CHECK(result.scored);
    CHECK(result.answer == Answer::Accept);
    CHECK(result.score == 28);
    CHECK(result.threshold == 20);
    CHECK(result.top[0] == TreatyFactor{20201, 20});
    CHECK(result.top[1] == TreatyFactor{20206, -9});
    CHECK(result.top[2] == TreatyFactor{20203, 8});
    CHECK(out.is_consistent());
    CHECK(out.child_count(economy::kRootNode) == 7);
    CHECK(points(out, 20202) == 4);
    CHECK(points(out, 20205) == 5);
    CHECK(scene.world.compute_hash().total == before.total);

    economy::Breakdown threshold_out;
    CHECK(treaty_accept_threshold(scene.world,
                                  scene.rules,
                                  scene.bride_house,
                                  scene.groom_house,
                                  OfferKind::Alliance,
                                  scene.query,
                                  &threshold_out) == 20);
    CHECK(threshold_out.is_consistent());
}

TEST_CASE("diplomacy acceptance: absent relations stay absent and zero trust stays zero") {
    AcceptanceScene scene;
    CHECK(scene.world.find_relation(scene.bride_house, scene.groom_house) == nullptr);
    economy::Breakdown out;
    CHECK(scene.decide(1, &out).score == 13);
    CHECK(points(out, 20201) == 0);
    CHECK(points(out, 20202) == 0);
    CHECK(scene.world.find_relation(scene.bride_house, scene.groom_house) == nullptr);
    scene.trust(0);
    CHECK(scene.decide(1, &out).score == -7);
    CHECK(points(out, 20202) == -20);
    REQUIRE(scene.world.set_crisis_suspicion({scene.groom_house, 10000, 3, scene.world.today()}));
    CHECK(scene.decide(1, &out).score == -37);
    CHECK(points(out, 20206) == -30);
}

TEST_CASE("diplomacy acceptance: cautious counter softens once and validates each candidate") {
    AcceptanceScene scene;
    scene.dip_a1();
    scene.trait(2, "cautious");
    const auto result = scene.decide();
    CHECK(result.answer == Answer::Counter);
    CHECK(result.score == 28);
    CHECK(result.threshold == 30);
    REQUIRE(result.counter.has_value());
    CHECK(result.counter->months == 36);
    auto candidate = scene.query;
    candidate.terms = *result.counter;
    CHECK(
        treaty_accept_score(
            scene.world, scene.rules, scene.bride_house, scene.groom_house, OfferKind::Alliance, candidate) ==
        30);
    CHECK(scene.decide(1).answer == Answer::Refuse);
    CHECK_FALSE(scene.decide(1).counter.has_value());
    scene.rules.treaties[0].min_months = 48;
    CHECK(scene.decide().answer == Answer::Refuse);
    CHECK_FALSE(scene.decide().counter.has_value());
    CHECK(scene.decide(2).denial == TreatyDenial::BadTerms);
    scene.query.terms.months = 23;
    CHECK(scene.decide().denial == TreatyDenial::BadTerms);
    CHECK_FALSE(scene.decide().scored);
}

TEST_CASE("diplomacy acceptance: collateral affordability and bounded counter candidates") {
    AcceptanceScene scene;
    REQUIRE(scene.world.enable_economy(scene.third_house));
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.groom_house), 10000));
    scene.trust(72);
    scene.query.terms.months = 24;
    scene.query.terms.amount_kop = 10000;
    auto decision = evaluate_treaty(
        scene.world, scene.rules, scene.bride_house, scene.groom_house, OfferKind::Pledge, scene.query);
    CHECK(decision.scored);
    CHECK(decision.answer == Answer::Refuse);  // Increased collateral is unaffordable; shorter still fails.
    CHECK_FALSE(decision.counter.has_value());
    scene.query.terms.amount_kop = 10001;
    decision = evaluate_treaty(
        scene.world, scene.rules, scene.bride_house, scene.groom_house, OfferKind::Pledge, scene.query);
    CHECK(decision.denial == TreatyDenial::NoMoney);
    CHECK_FALSE(decision.scored);
    scene.query.terms.amount_kop = 500001;
    CHECK(validate_treaty_terms(scene.world,
                                scene.rules,
                                scene.bride_house,
                                scene.groom_house,
                                OfferKind::Pledge,
                                scene.query.terms) == TreatyDenial::BadTerms);
}

TEST_CASE("diplomacy acceptance: ties use factor code and explanations keep numeric order") {
    AcceptanceScene scene;
    scene.opinion(10);
    economy::Breakdown out;
    const auto result = scene.decide(1, &out);
    CHECK(result.top[0] == TreatyFactor{20203, 8});
    CHECK(result.top[1] == TreatyFactor{20201, 5});
    CHECK(result.top[2] == TreatyFactor{20205, 5});
    std::uint16_t previous = 0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        const auto& node = out.node(static_cast<economy::NodeIndex>(i));
        if (node.parent == economy::kRootNode) {
            CHECK(node.code > previous);
            previous = node.code;
        }
    }
    economy::Breakdown again;
    CHECK(scene.decide(1, &again).top == result.top);
    CHECK(again == out);
}

TEST_CASE("diplomacy acceptance: grudges truncate toward zero and value clamps additively") {
    AcceptanceScene scene;
    scene.opinion(-7);
    scene.trust(49);
    economy::Breakdown out;
    (void)scene.decide(1, &out);
    CHECK(points(out, 20201) == -3);
    CHECK(points(out, 20202) == 0);
    CHECK(points(out, 20207) == -1);
    CHECK(out.is_consistent());
    scene.trait(8, "greedy");
    scene.rules.accept_value_cap = 10;
    (void)scene.decide(1, &out);
    CHECK(points(out, 20203) == 10);
    CHECK(points(out, 20225) == 4);
    CHECK(points(out, 20226) == -2);
    CHECK(out.is_consistent());
}

TEST_CASE("diplomacy acceptance: hard refusals carry no fabricated score") {
    AcceptanceScene scene;
    scene.trust(50);
    auto relation = *scene.world.find_relation(scene.bride_house, scene.groom_house);
    relation.flags = kRelationFeud;
    REQUIRE(scene.world.set_relation(relation));
    economy::Breakdown out;
    CHECK(scene.decide(0, &out).denial == TreatyDenial::Feud);
    CHECK_FALSE(scene.decide().scored);
    CHECK(out.empty());
    scene.rules.treaties[0].enabled = false;
    CHECK(scene.decide().denial == TreatyDenial::KindDisabled);
}

TEST_CASE("diplomacy acceptance: hidden traits and current goals affect answers but never forecasts") {
    AcceptanceScene scene;
    scene.dip_a1();
    const auto forecast = [&] {
        return treaty_forecast(
            scene.world, scene.rules, scene.groom_house, scene.bride_house, OfferKind::Alliance, scene.query);
    };
    const auto before = forecast();
    CHECK(before.score == 23);  // Goal fallback is private.
    scene.trait(2, "cautious");
    CHECK(scene.decide().threshold == 30);
    CHECK(forecast().threshold == before.threshold);
    REQUIRE(scene.world.enable_ai(ai::Difficulty::Realistic, 0));
    ai::Agent agent;
    agent.dynasty = scene.bride_house;
    agent.kind = ai::AgentKind::Dynasty;
    agent.mode = HouseAiMode::Agent;
    agent.due = scene.world.today();
    REQUIRE(scene.world.set_ai_agent(agent));
    const auto ai_rules = ai::AiRules::defaults();
    scene.content.ai = &ai_rules;
    CHECK(scene.decide(1).score == 23);
    ai::Goal goal;
    goal.dynasty = scene.bride_house;
    goal.goal = ai::GoalKind::ProtectSelf;
    goal.utility = 1000;
    REQUIRE(scene.world.set_ai_goal(goal));
    CHECK(scene.decide(1).score == 33);
    CHECK(scene.decide(1).answer == Answer::Accept);
    CHECK(forecast().score == before.score);
    CHECK(forecast().threshold == before.threshold);
    agent.archetype = ai::Archetype::Schemer;
    REQUIRE(scene.world.set_ai_agent(agent));
    CHECK(scene.decide(1).threshold == 35);
    CHECK(forecast().threshold == before.threshold);
    const std::array<std::uint16_t, 1> visible{2};
    scene.query.public_traits = visible;
    CHECK(forecast().threshold == 30);
}

TEST_CASE("diplomacy acceptance: eight treaties are a hard refusal before scoring") {
    AcceptanceScene scene;
    for (std::size_t i = 0; i < kMaxTreatiesPerHouse; ++i) {
        const auto house = scene.world.create_dynasty({});
        (void)scene.person(house, Sex::Male);
        TreatyRow treaty;
        treaty.a = scene.bride_house;
        treaty.b = house;
        treaty.start = scene.world.today();
        treaty.end = scene.world.today() + 360;
        REQUIRE(scene.world.add_treaty(treaty).has_value());
    }
    const auto result = scene.decide();
    CHECK(result.denial == TreatyDenial::Limit);
    CHECK_FALSE(result.scored);
    CHECK(result.top == std::array<TreatyFactor, 3>{});
}

TEST_CASE("diplomacy acceptance: pledge roles, favor debt and negative value use the same arithmetic") {
    AcceptanceScene scene;
    REQUIRE(scene.world.enable_economy(scene.third_house));
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(scene.bride_house), 500000));
    scene.query.terms.months = 36;
    scene.query.terms.amount_kop = 500000;
    scene.query.terms.depositor = 1;
    scene.trait(8, "greedy");
    economy::Breakdown out;
    (void)treaty_accept_score(
        scene.world, scene.rules, scene.bride_house, scene.groom_house, OfferKind::Pledge, scene.query, &out);
    CHECK(points(out, 20203) == -25);
    CHECK(points(out, 20225) == 0);  // Greed does not amplify a loss.
    REQUIRE(scene.world.set_favor({scene.bride_house, scene.groom_house, 1, scene.world.today()}));
    (void)treaty_accept_score(
        scene.world, scene.rules, scene.bride_house, scene.groom_house, OfferKind::Pledge, scene.query, &out);
    CHECK(points(out, 20224) == 30);
    CHECK(points(out, 20203) == 7);  // (5 - 30 + 30) * 1.5, toward zero.
    CHECK(out.is_consistent());
}

TEST_CASE("diplomacy acceptance: claim support reuses E12 strength and risk is supporter only") {
    AcceptanceScene scene;
    scene.rules.treaties[3].enabled = true;
    scene.query.terms.months = 36;
    scene.query.terms.claimant = scene.groom;
    crisis::Claim claim;
    claim.claimant = scene.groom;
    claim.house = scene.groom_house;
    claim.pressed = scene.world.today();
    REQUIRE(scene.world.set_crisis_claim(claim));
    const auto crisis_rules = crisis::CrisisRules::defaults();
    scene.content.crisis = &crisis_rules;
    const auto strength = crisis::claim_strength(
        scene.world, scene.groom, crisis::throne_predecessor(scene.world), scene.content);
    economy::Breakdown out;
    const auto result = evaluate_treaty(scene.world,
                                        scene.rules,
                                        scene.bride_house,
                                        scene.groom_house,
                                        OfferKind::ClaimSupport,
                                        scene.query,
                                        0,
                                        &out);
    CHECK(result.scored);
    CHECK(points(out, 20223) == strength.strength_x100 / 100 / 4 - 10);
    CHECK(points(out, 20230) == -10);
    CHECK_FALSE(result.counter.has_value());
    (void)treaty_accept_score(scene.world,
                              scene.rules,
                              scene.groom_house,
                              scene.bride_house,
                              OfferKind::ClaimSupport,
                              scene.query,
                              &out);
    CHECK(points(out, 20223) == 30);
    CHECK(points(out, 20230) == 0);
    CHECK(out.is_consistent());
}
