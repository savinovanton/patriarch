#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::Fixed32;

constexpr auto kToday = Date::from_ymd(1703, 7, 1);
constexpr auto kCreated = kToday - 12 * 7;
constexpr DynastyId kCrown{0}, kOrganizer{1}, kCandidate{2};
constexpr court::OfficeTypeId kColonel = 8;
constexpr court::OfficeTypeId kGeneral = 9;

struct Fixture {
    World world{kToday, 413};
    CrisisRules rules = CrisisRules::defaults();
    CourtRules court_rules = CourtRules::defaults();
    PlotId plot = 0;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kOrganizer, kCandidate}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
            REQUIRE(world.set_dynasty_head(house, person(house)));
        }
        REQUIRE(world.enable_economy(kCrown));
        Realm realm;
        realm.enabled = 1;
        realm.emperor = head(kCrown);
        realm.throne_house = realm.line_house = kCrown;
        realm.reign_start = kCreated - 365;
        realm.stability_x100 = 5800;
        realm.band = 1;
        REQUIRE(world.set_crisis_realm(realm));

        Plot opening;
        opening.organizer = kOrganizer;
        opening.organizer_char = head(kOrganizer);
        opening.candidate = head(kCandidate);
        opening.target = head(kCrown);
        opening.created = kCreated;
        opening.secrecy_x100 = 5800;
        opening.exposure_x100 = 1000;
        const auto id = world.add_crisis_plot(opening);
        REQUIRE(id.has_value());
        plot = *id;
    }

    CharacterId person(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.skills.fill(Fixed32::from_int(15));
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    CharacterId head(DynastyId house) const { return world.dynasties().head[house.index()]; }

    void appoint(court::OfficeTypeId type, CharacterId holder) {
        REQUIRE(world.add_court_office({.type = type,
                                        .locus = 0,
                                        .holder = holder,
                                        .appointer = kCrown,
                                        .since = kToday,
                                        .patron = {}}));
    }

    void contribute(CharacterId character, const std::array<std::int16_t, kContributionKinds>& points) {
        const auto* existing = world.find_crisis_plot_member(plot, character);
        REQUIRE(existing != nullptr);
        auto member = *existing;
        member.contrib = points;
        REQUIRE(world.update_crisis_plot_member(member));
    }

    CharacterId join(DynastyId house) {
        const auto character = person(house);
        REQUIRE(world.add_crisis_plot_member(
            {.plot = plot, .character = character, .dynasty = house, .joined = kToday}));
        return character;
    }
};

}  // namespace

TEST_CASE("crisis plots: capacity uses house resources and subtracts committed points") {
    Fixture f;
    auto& w = f.world;
    w.add_honor(kOrganizer, 600);
    REQUIRE(w.set_initial_treasury(economy::AccountRef::of(kOrganizer), 8001));
    f.appoint(kGeneral, f.head(kOrganizer));
    CHECK(plot_capacity(w, kOrganizer, Contribution::Access, f.rules, f.court_rules) == 5);
    f.appoint(kColonel, f.person(kOrganizer));
    CHECK(plot_capacity(w, kOrganizer, Contribution::Access, f.rules, f.court_rules) == 20);

    f.contribute(f.head(kOrganizer), {10, 4, 9, 6, 8});
    f.contribute(f.join(kOrganizer), {0, 3, 1, 2, 1});
    CHECK(plot_strength(w, f.plot) == 44);
    CHECK(plot_capacity(w, kOrganizer, Contribution::Money, f.rules, f.court_rules) == 4);
    CHECK(plot_capacity(w, kOrganizer, Contribution::Forces, f.rules, f.court_rules) == 9);
    CHECK(plot_capacity(w, kOrganizer, Contribution::Influence, f.rules, f.court_rules) == 2);
    CHECK(plot_capacity(w, kOrganizer, Contribution::Access, f.rules, f.court_rules) == 12);
    CHECK(plot_capacity(w, kOrganizer, Contribution::Information, f.rules, f.court_rules) == 6);
    f.contribute(f.join(kCandidate), {900, 0, 0, 0, 0});
    CHECK(plot_strength(w, f.plot) == 100);
}

TEST_CASE("crisis plots: invitations account for stance, loyalty, disgrace, party and stability") {
    Fixture f;
    auto& w = f.world;
    const auto& plot = *w.find_crisis_plot(f.plot);
    economy::Breakdown explanation;
    CHECK(invite_score_x100(w, plot, kOrganizer, f.rules, f.court_rules, &explanation) == 0);
    REQUIRE(w.set_crisis_stance({kOrganizer, Stance::Plotter, 1123, kCreated}));
    CHECK(invite_score_x100(w, plot, kOrganizer, f.rules, f.court_rules) == 3664);
    REQUIRE(w.set_court_favor({.dynasty = kCandidate, .party = court::Party::OldNobility}));
    REQUIRE(w.set_court_favor({.dynasty = kOrganizer, .party = court::Party::OldNobility}));
    CHECK(invite_score_x100(w, plot, kOrganizer, f.rules, f.court_rules) == 4664);
    REQUIRE(w.set_court_disgrace({f.person(kOrganizer), kToday + 10, court::DisgraceReason::Sovereign}));
    auto realm = w.crisis().realm;
    realm.stability_x100 = 7000;
    REQUIRE(w.set_crisis_realm(realm));
    const auto score = invite_score_x100(w, plot, kOrganizer, f.rules, f.court_rules, &explanation);
    CHECK(score == 5164);
    CHECK(explanation.root().code == 16300);
    CHECK(explanation.total() == std::int64_t{score} * Fixed32::one_raw / 100);
    CHECK(explanation.is_consistent());
    REQUIRE(w.set_crisis_stance({kOrganizer, Stance::Loyalist, 1123, kCreated}));
    CHECK(invite_score_x100(w, plot, kOrganizer, f.rules, f.court_rules, &explanation) == -4836);
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis plots: the weekly disclosure forecast uses the current exposure and secrecy") {
    Fixture f;
    auto& w = f.world;
    REQUIRE(w.set_crisis_suspicion({kOrganizer, 2000, 0, kCreated}));
    auto plot = *w.find_crisis_plot(f.plot);
    const auto isolated = calculate_plot_week(w, plot, f.rules);
    CHECK(isolated.idle);
    f.contribute(f.head(kOrganizer), {0, 0, 15, 0, 10});
    (void)f.join(kCandidate);
    (void)f.join(kCandidate);
    (void)f.join(kOrganizer);
    economy::Breakdown explanation;
    const auto week = calculate_plot_week(w, plot, f.rules, &explanation);
    CHECK_FALSE(week.idle);
    CHECK(week.readiness_x100 == 125);
    CHECK(week.secrecy_x100 == 5770);
    CHECK(week.exposure_x100 == 1300);
    CHECK(week.detect_pm == 30);
    CHECK(week.detect_pm > isolated.detect_pm);
    CHECK(explanation.root().code == 16310);
    CHECK(explanation.total() == week.detect_pm);
    CHECK(explanation.is_consistent());

    plot.exposure_x100 += 100;
    CHECK(calculate_plot_week(w, plot, f.rules).detect_pm > week.detect_pm);
    plot.exposure_x100 -= 100;
    plot.secrecy_x100 -= 1000;
    CHECK(calculate_plot_week(w, plot, f.rules).detect_pm > week.detect_pm);
    plot.secrecy_x100 += 1000;
    auto realm = w.crisis().realm;
    realm.band = 0;
    realm.stability_x100 = 7000;
    REQUIRE(w.set_crisis_realm(realm));
    const auto order = calculate_plot_week(w, plot, f.rules, &explanation);
    CHECK(order.detect_pm == 39);
    CHECK(order.readiness_x100 == 62);
    CHECK(explanation.total() == order.detect_pm);
    CHECK(explanation.is_consistent());
}
