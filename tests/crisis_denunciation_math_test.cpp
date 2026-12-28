#include "pat/sim/crisis/denunciation_math.hpp"

#include <doctest/doctest.h>

#include "crisis_plot_fixture.hpp"

namespace {

using namespace pat::test::crisis_plot;
using pat::sim::economy::Breakdown;

TEST_CASE("crisis denunciation math: active membership and named plots") {
    Fixture fixture;
    const auto plot = fixture.start();
    auto opening = *fixture.world.find_crisis_plot(plot);
    opening.secrecy_x100 = 5800;
    REQUIRE(fixture.world.update_crisis_plot(opening));
    Denunciation report{};
    report.denouncer = kPlayer;
    report.accused = kOrganizer;
    Breakdown details;
    auto chance = denunciation_chance(fixture.world, *fixture.rules, report, &details);
    CHECK(chance.truth);
    CHECK(chance.plot == plot);
    CHECK(chance.p_confirm == 668);
    CHECK(chance.false_expose == 0);
    CHECK(details.total() == chance.p_confirm);
    CHECK(details.is_consistent());

    report.plot = plot + 1;
    chance = denunciation_chance(fixture.world, *fixture.rules, report, &details);
    CHECK_FALSE(chance.truth);
    CHECK(chance.plot == 0);
    CHECK(chance.p_confirm == 0);
    CHECK(chance.false_expose == 600);
    CHECK(details.total() == chance.false_expose);
    CHECK(details.root().code == 16214);
    fixture.world.add_honor(kPlayer, 170);
    CHECK(denunciation_chance(fixture.world, *fixture.rules, report).credibility == 17);
    CHECK(details.is_consistent());

    report.plot = plot;
    report.accused = kAlly;
    CHECK_FALSE(denunciation_chance(fixture.world, *fixture.rules, report).truth);
    auto changed = *fixture.world.find_crisis_plot(plot);
    changed.state = PlotState::Executing;
    changed.decision = fixture.world.today();
    REQUIRE(fixture.world.update_crisis_plot(changed));
    report.accused = kOrganizer;
    CHECK_FALSE(denunciation_chance(fixture.world, *fixture.rules, report).truth);
}

TEST_CASE("crisis denunciation math: credibility and probability limits use rules") {
    Fixture fixture;
    const auto plot = fixture.start();
    auto opening = *fixture.world.find_crisis_plot(plot);
    opening.secrecy_x100 = 5800;
    REQUIRE(fixture.world.update_crisis_plot(opening));
    court::Favor favor{};
    favor.dynasty = kPlayer;
    favor.favor_x100 = 10000;
    REQUIRE(fixture.world.set_court_favor(favor));
    fixture.world.add_honor(kPlayer, 10000);
    Denunciation report{};
    report.denouncer = kPlayer;
    report.accused = kOrganizer;
    report.plot = plot;
    auto chance = denunciation_chance(fixture.world, *fixture.rules, report);
    CHECK(chance.credibility == 150);
    CHECK(chance.p_confirm == 818);
    auto rules = *fixture.rules;
    rules.balance.suspicion_confirm_max = 700;
    Breakdown details;
    chance = denunciation_chance(fixture.world, rules, report, &details);
    CHECK(chance.p_confirm == 700);
    CHECK(details.is_consistent());
    report.accused = kAlly;
    chance = denunciation_chance(fixture.world, rules, report, &details);
    CHECK(chance.false_expose == 450);
    rules.balance.suspicion_false_expose_min = 500;
    chance = denunciation_chance(fixture.world, rules, report, &details);
    CHECK(chance.false_expose == 500);
    CHECK(details.is_consistent());
}

TEST_CASE("crisis denunciation math: supplied roll boundaries") {
    DenunciationChance chance{.truth = true, .p_confirm = 100};
    CHECK(denunciation_verdict(chance, 99) == 1);
    CHECK(denunciation_verdict(chance, 100) == 3);
    chance = {.false_expose = 600};
    CHECK(denunciation_verdict(chance, 599) == 2);
    CHECK(denunciation_verdict(chance, 600) == 3);
    CHECK(denunciation_verdict(chance, 999) == 3);
}

}  // namespace
