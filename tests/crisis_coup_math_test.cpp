#include "pat/sim/court/party_weight.hpp"
#include "pat/sim/crisis/coup_math.hpp"
#include "pat/sim/crisis/throne.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>

#include "crisis_plot_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::crisis;
using namespace pat::test::crisis_plot;

std::int32_t term(const CoupEstimate& estimate, CoupTerm key) {
    return estimate.terms[static_cast<std::size_t>(key)];
}
}  // namespace

TEST_CASE("crisis coup math: THR-A3 and exact outcome cutoffs share one estimate") {
    const auto rules = CrisisRules::defaults();
    const CoupInputs inputs{
        .guard_control_x100 = 7000,
        .guard_pull_x100 = 6000,
        .strength_x100 = 7000,
        .claim_strength_x100 = 6000,
        .secrecy_x100 = 6700,
        .authority_x100 = 4000,
        .loyal_factions_x100 = 3000,
    };
    const auto result = estimate_coup(inputs, rules);
    const std::array<std::int32_t, kCoupTerms> terms{2100, 2100, 1200, 804, 350, 1000, 600, 0, 0};
    CHECK(result.terms == terms);
    CHECK(result.coup_power_x100 == 6204);
    CHECK(result.resist_power_x100 == 1950);
    CHECK(result.diff_x100 == 4254);
    CHECK(result.p_success == 891);
    CHECK(result.p_partial == 56);
    CHECK(roll_coup(result, rules, 0).outcome == CoupOutcome::Success);
    CHECK(roll_coup(result, rules, 890).outcome == CoupOutcome::Success);
    CHECK(roll_coup(result, rules, 890).severity == 0);
    CHECK(roll_coup(result, rules, 891).outcome == CoupOutcome::Partial);
    CHECK(roll_coup(result, rules, 946).outcome == CoupOutcome::Partial);
    CHECK(roll_coup(result, rules, 946).severity == 0);
    CHECK(roll_coup(result, rules, 947).outcome == CoupOutcome::Failed);
    CHECK(roll_coup(result, rules, 999).severity == 2);
}

TEST_CASE("crisis coup math: probability clamps, suspicion, and failed severity boundaries") {
    const auto rules = CrisisRules::defaults();
    const auto strong = estimate_coup({.guard_control_x100 = 10000,
                                       .guard_pull_x100 = 10000,
                                       .strength_x100 = 10000,
                                       .claim_strength_x100 = 10000,
                                       .secrecy_x100 = 10000},
                                      rules);
    CHECK(strong.p_success == 970);
    CHECK(strong.p_partial == 19);
    const auto weak = estimate_coup({.guard_control_x100 = 10000,
                                     .authority_x100 = 10000,
                                     .loyal_factions_x100 = 10000,
                                     .organizer_suspicion_x100 = 6000,
                                     .known = true},
                                    rules);
    CHECK(weak.p_success == 20);
    CHECK(weak.p_partial == 98);
    CHECK(term(weak, CoupTerm::Alert) == 1500);
    CHECK(term(estimate_coup({.organizer_suspicion_x100 = 5999}, rules), CoupTerm::Alert) == 0);
    CHECK(term(estimate_coup({.organizer_suspicion_x100 = 6000}, rules), CoupTerm::Alert) == 500);

    const auto hard = estimate_coup({.authority_x100 = 6000}, rules);
    const auto mild = estimate_coup({.authority_x100 = 6004}, rules);
    REQUIRE(hard.diff_x100 == -1500);
    REQUIRE(mild.diff_x100 == -1501);
    CHECK(roll_coup(hard, rules, 999).severity == 2);
    CHECK(roll_coup(mild, rules, 999).severity == 1);
    CHECK(term(estimate_coup({.guard_control_x100 = 1000, .guard_pull_x100 = 2000}, rules),
               CoupTerm::LoyalGarrison) == 0);
}

TEST_CASE("crisis coup math: altered rules preserve the sigmoid center and complement") {
    auto rules = CrisisRules::defaults();
    auto& b = rules.balance;
    b.coup_w_strength = 1000;
    b.coup_w_authority = 1000;
    b.coup_sigmoid_step = 5;
    b.coup_success_min = 0;
    b.coup_success_max = 1000;
    b.coup_partial_base = 400;
    b.coup_partial_slope = 0;
    const auto positive = estimate_coup({.strength_x100 = 4254}, rules);
    const auto negative = estimate_coup({.authority_x100 = 4254}, rules);
    CHECK(estimate_coup({}, rules).p_success == 500);
    CHECK(positive.p_success == 985);
    CHECK(negative.p_success == 15);
    CHECK(positive.p_partial == 6);
    CHECK(estimate_coup({.strength_x100 = 10000}, rules).p_success == 993);

    b.sigmoid.fill(500);
    CHECK(estimate_coup({.strength_x100 = 4254}, rules).p_success == 500);
}

TEST_CASE("crisis coup math: live weighted factions and a rival outside the plot") {
    Fixture f;
    const auto id = f.start();
    auto realm = f.world.crisis().realm;
    realm.guard_control_x100 = 4000;
    realm.authority_x100 = 7100;
    REQUIRE(f.world.set_crisis_realm(realm));
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 6100, 0, kStart}));
    f.world.add_honor(kAlly, 1000);
    REQUIRE(f.world.set_crisis_stance({kAlly, Stance::Loyalist, 5500, kStart}));
    REQUIRE(f.world.set_crisis_stance({kOrganizer, Stance::Plotter, 0, kStart}));
    REQUIRE(f.world.set_crisis_stance({kPlayer, Stance::Loyalist, 2000, kStart}));
    REQUIRE(f.world.die(f.head(kPlayer), CauseOfDeath::Illness));
    const auto& honor = f.world.dynasties().honor;
    const auto ally_weight = court::party_weight(honor[kAlly.index()], f.court_rules->balance);
    const auto organizer_weight = court::party_weight(honor[kOrganizer.index()], f.court_rules->balance);
    const auto expected_share = kMaxPointsX100 * ally_weight / (ally_weight + organizer_weight);

    const auto* leader = f.world.find_crisis_plot_member(id, f.head(kOrganizer));
    REQUIRE(leader != nullptr);
    auto member = *leader;
    member.contrib[static_cast<std::size_t>(Contribution::Access)] = 20;
    REQUIRE(f.world.update_crisis_plot_member(member));
    const auto* live_plot = f.world.find_crisis_plot(id);
    REQUIRE(live_plot != nullptr);
    auto vacancy_plot = *live_plot;
    const auto context = f.content();
    const auto occupied = coup_inputs(f.world, *live_plot, context);
    CHECK(occupied.authority_x100 == 7100);
    CHECK(occupied.rival_claim_x100 == 0);
    CHECK(occupied.guard_pull_x100 == plot_guard_pull_x100(f.world, id, *f.rules));
    CHECK(occupied.guard_pull_x100 > 0);
    CHECK(occupied.strength_x100 == 2000);
    CHECK(occupied.organizer_suspicion_x100 == 6100);
    CHECK(occupied.loyal_factions_x100 == expected_share);

    const auto sovereign = realm.emperor;
    const auto outsider = f.person(kAlly, Date::from_ymd(1677, 1, 1), sovereign);
    f.rules->claims.penalty_outside_line = 0;
    REQUIRE(f.world.set_crisis_claim({outsider, kAlly, ClaimBasis::Force, kStart}));
    REQUIRE(f.world.die(sovereign, CauseOfDeath::Illness));
    apply_transfer(f.world, {{}, 5, 90, InterregnumReason::Contested}, context);
    vacancy_plot.target = {};
    const auto vacancy_id = f.world.add_crisis_plot(vacancy_plot);
    REQUIRE(vacancy_id.has_value());
    const auto* plot = f.world.find_crisis_plot(*vacancy_id);
    REQUIRE(plot != nullptr);
    REQUIRE(f.world.crisis_plot_of(outsider) == 0);
    REQUIRE(throne_predecessor(f.world) == sovereign);
    const auto vacant = coup_inputs(f.world, *plot, context);
    CHECK(vacant.throne_vacant);
    const auto rival = claim_strength(f.world, outsider, sovereign, context).strength_x100;
    REQUIRE(rival > 0);
    CHECK(vacant.rival_claim_x100 == rival);
    const auto claimant = claim_strength(f.world, f.candidate, sovereign, context);
    CHECK(vacant.claim_strength_x100 == claimant.strength_x100);
    const auto estimate = estimate_coup(vacant, *f.rules);
    CHECK(term(estimate, CoupTerm::Authority) == 0);
    CHECK(term(estimate, CoupTerm::RivalClaim) == rival * f.rules->balance.coup_w_legit / kPermille);
}
