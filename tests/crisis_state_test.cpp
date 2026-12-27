// E12-T02: the throne crisis tables of the World (docs/dev/throne-crisis-model.md sections 4 and 12):
// storage API, bounds, derived indexes, the structural invariants, the rule-dependent
// check_crisis_invariants() and a model test of random sequences of writes against a simplified model.
// Saving and hashing: crisis_save_test.cpp (E12-T03).

#include "pat/core/fixed.hpp"
#include "pat/core/rng.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/crisis/emperor.hpp"
#include "pat/sim/crisis/invariants.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/mortality.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "state_sections_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

constexpr std::uint32_t kDynasties = 4;

Date today() {
    return Date::from_ymd(1703, 5, 20);
}

World make_world() {
    World world(today(), 1703);
    REQUIRE(world.enable_dynasty_mode());
    for (std::uint32_t i = 0; i < kDynasties; ++i) {
        REQUIRE(world.create_dynasty(StringId(100 + i)) == DynastyId(i));
        REQUIRE(world.create_province(StringId(200 + i), DynastyId(i), Fixed32::from_int(100)) ==
                ProvinceId(i));
    }
    return world;
}

CharacterId person(World& world, std::uint32_t dynasty = 0) {
    CharacterInit init;
    init.dynasty = DynastyId(dynasty);
    init.sex = Sex::Male;
    init.birth_date = Date::from_ymd(1670, 1, 1);
    const CharacterId id = world.create_character(init);
    REQUIRE(id.valid());
    return id;
}

/// An enabled realm with `emperor` of dynasty 0 on the throne.
Realm realm_with(CharacterId emperor) {
    Realm row;
    row.enabled = 1;
    row.throne_house = DynastyId(0);
    row.line_house = DynastyId(0);
    row.emperor = emperor;
    row.reign_start = Date::from_ymd(1682, 4, 27);
    row.stability_x100 = 5800;
    row.authority_x100 = 6000;
    row.guard_control_x100 = 6000;
    return row;
}

/// A world with dynasty mode, an emperor of dynasty 0 and the crisis enabled.
struct Fixture {
    World world = make_world();
    CharacterId emperor;

    Fixture() {
        emperor = person(world, 0);
        REQUIRE(world.set_crisis_realm(realm_with(emperor)));
    }
};

Plot plot_by(CharacterId organizer, std::uint32_t dynasty, CharacterId candidate, CharacterId target) {
    Plot row;
    row.organizer = DynastyId(dynasty);
    row.organizer_char = organizer;
    row.candidate = candidate;
    row.target = target;
    row.created = today();
    row.secrecy_x100 = 6700;
    return row;
}

PlotMember member(PlotId plot, CharacterId character, std::uint32_t dynasty) {
    PlotMember row;
    row.plot = plot;
    row.character = character;
    row.dynasty = DynastyId(dynasty);
    row.joined = today();
    return row;
}

Claim claim(CharacterId claimant, std::uint32_t house, ClaimBasis basis = ClaimBasis::Blood) {
    Claim row;
    row.claimant = claimant;
    row.house = DynastyId(house);
    row.basis = basis;
    row.pressed = today();
    return row;
}

Denunciation denunciation(std::uint32_t denouncer, std::uint32_t accused, PlotId plot = 0) {
    Denunciation row;
    row.denouncer = DynastyId(denouncer);
    row.accused = DynastyId(accused);
    row.plot = plot;
    row.filed = today();
    row.resolve_on = today() + 30;
    return row;
}

CoupLogEntry outcome(PlotId plot, CoupOutcome result, CharacterId candidate, CharacterId target) {
    CoupLogEntry row;
    row.plot = plot;
    row.date = today();
    row.organizer = DynastyId(1);
    row.candidate = candidate;
    row.target = target;
    row.outcome = result;
    if (result != CoupOutcome::PlotExposed) {
        row.roll = 412;
        row.p_success = 891;
        row.p_partial = 56;
        row.terms = {2100, 2100, 1200, 804, 350, 1000, 600, 0, 0};
    }
    if (result == CoupOutcome::Failed) {
        row.severity = 2;
    }
    return row;
}

bool has_problem(const World& world, std::string_view prefix) {
    const auto problems = world.check_invariants();
    return std::ranges::any_of(problems, [&](const std::string& p) { return p.starts_with(prefix); });
}

void require_rule_valid(const World& world, const CrisisRules& rules) {
    const auto problems = check_crisis_invariants(world, rules);
    for (const auto& problem : problems) {
        MESSAGE(problem);
    }
    REQUIRE(problems.empty());
}

}  // namespace

TEST_CASE("crisis: a world without a crisis has the default state and keeps its hash") {
    World world = make_world();
    CHECK(world.crisis() == State{});
    CHECK(world.crisis_suspicion_x100(DynastyId(0)) == 0);
    CHECK(world.crisis_plot_of(CharacterId(0)) == 0);
    pat::test::require_valid(world);
    require_rule_valid(world, CrisisRules::defaults());

    const CharacterId emperor = person(world, 0);
    const CharacterId plotter = person(world, 1);
    const WorldHash before = world.compute_hash();
    REQUIRE(world.set_crisis_realm(realm_with(emperor)));
    REQUIRE(world.add_crisis_plot(plot_by(plotter, 1, plotter, emperor)));
    Suspicion suspicion;
    suspicion.dynasty = DynastyId(1);
    suspicion.value_x100 = 4200;
    suspicion.since = today();
    REQUIRE(world.set_crisis_suspicion(suspicion));
    // E12-T03 hashes the tables in parts 42 (Realm), 43 (suspicion) and 45 (plots) only.
    const WorldHash after = world.compute_hash();
    CHECK_FALSE(after.total == before.total);
    for (std::size_t part = 0; part < kExtPartCount; ++part) {
        CAPTURE(part);
        CHECK((after.ext[part] != before.ext[part]) == (part == 42 || part == 43 || part == 45));
    }
    pat::test::require_valid(world);
}

TEST_CASE("crisis: writers refuse outside dynasty mode and while the crisis is disabled") {
    World plain(today(), 1);
    REQUIRE(plain.create_dynasty(StringId(1)) == DynastyId(0));
    Realm row;
    row.enabled = 1;
    row.throne_house = DynastyId(0);
    row.line_house = DynastyId(0);
    CHECK_FALSE(plain.set_crisis_realm(row));
    CHECK(plain.crisis() == State{});

    World world = make_world();
    const CharacterId a = person(world, 1);
    Suspicion suspicion;
    suspicion.dynasty = DynastyId(1);
    suspicion.value_x100 = 100;
    suspicion.since = today();
    CHECK_FALSE(world.set_crisis_suspicion(suspicion));
    CHECK_FALSE(world.set_crisis_claim(claim(a, 1)));
    CHECK_FALSE(world.add_crisis_plot(plot_by(a, 1, a, CharacterId{})));
    CHECK_FALSE(world.add_crisis_denunciation(denunciation(1, 2)));
    CHECK(world.crisis() == State{});
    pat::test::require_valid(world);
}

TEST_CASE("crisis: the realm row, the interregnum and disabling") {
    World world = make_world();
    const CharacterId emperor = person(world, 0);
    const CharacterId stranger = person(world, 1);

    // C-2: the emperor is a living member of the throne house.
    CHECK_FALSE(world.set_crisis_realm(realm_with(stranger)));
    Realm bad_house = realm_with(emperor);
    bad_house.throne_house = DynastyId(9);
    CHECK_FALSE(world.set_crisis_realm(bad_house));
    // C-3: values within 0...100 points.
    Realm high = realm_with(emperor);
    high.stability_x100 = 10001;
    CHECK_FALSE(world.set_crisis_realm(high));
    Realm phase = realm_with(emperor);
    phase.phase = 4;  // reserved for E18
    phase.max_phase = 4;
    CHECK_FALSE(world.set_crisis_realm(phase));
    Realm agenda = realm_with(emperor);
    agenda.agenda[0] = {2, -2, today(), 0};
    agenda.agenda[1] = {2, 1, today(), 0};  // the same project twice
    CHECK_FALSE(world.set_crisis_realm(agenda));
    agenda.agenda[1] = {3, 1, today(), 500};
    REQUIRE(world.set_crisis_realm(agenda));
    pat::test::require_valid(world);

    // A vacant throne is an interregnum in phase 3.
    Realm vacant = realm_with(CharacterId{});
    vacant.interregnum_since = today();
    vacant.interregnum_until = today() + 90;
    vacant.interregnum_reason = InterregnumReason::NoHeir;
    CHECK_FALSE(world.set_crisis_realm(vacant));
    vacant.phase = 3;
    vacant.max_phase = 3;
    REQUIRE(world.set_crisis_realm(vacant));
    pat::test::require_valid(world);
    Realm both = realm_with(emperor);
    both.interregnum_since = today();
    both.interregnum_until = today() + 90;
    CHECK_FALSE(world.set_crisis_realm(both));

    // The counters belong to World: a writer cannot move them.
    REQUIRE(world.add_crisis_plot(plot_by(stranger, 1, stranger, CharacterId{})));
    Realm counters = vacant;
    counters.next_plot_id = 77;
    REQUIRE(world.set_crisis_realm(counters));
    CHECK(world.crisis().realm.next_plot_id == 2);

    // Disabling needs empty tables and a default row, and gives back the world without a crisis.
    CHECK_FALSE(world.set_crisis_realm(Realm{}));
    REQUIRE(world.remove_crisis_plot(1));
    Realm half;
    half.stability_x100 = 1;
    CHECK_FALSE(world.set_crisis_realm(half));
    REQUIRE(world.set_crisis_realm(Realm{}));
    CHECK(world.crisis() == State{});
    pat::test::require_valid(world);
}

TEST_CASE("crisis: suspicion rows exist only while not zero") {
    Fixture f;
    Suspicion row;
    row.dynasty = DynastyId(2);
    row.value_x100 = 6100;
    row.band = 2;
    row.since = today();
    REQUIRE(f.world.set_crisis_suspicion(row));
    CHECK(f.world.crisis_suspicion_x100(DynastyId(2)) == 6100);
    CHECK(*f.world.crisis_suspicion_row(DynastyId(2)) == row);
    row.value_x100 = 10001;
    CHECK_FALSE(f.world.set_crisis_suspicion(row));
    row.value_x100 = 100;
    row.band = 4;
    CHECK_FALSE(f.world.set_crisis_suspicion(row));
    row.dynasty = DynastyId(9);
    row.band = 0;
    CHECK_FALSE(f.world.set_crisis_suspicion(row));
    Suspicion zero;
    zero.dynasty = DynastyId(2);
    REQUIRE(f.world.set_crisis_suspicion(zero));
    CHECK(f.world.crisis_suspicion_row(DynastyId(2)) == nullptr);
    CHECK(f.world.crisis().suspicion.empty());
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: claims, the house index and support") {
    Fixture f;
    const CharacterId a = person(f.world, 1);
    const CharacterId b = person(f.world, 1);
    const CharacterId c = person(f.world, 2);
    REQUIRE(f.world.set_crisis_claim(claim(b, 1)));
    REQUIRE(f.world.set_crisis_claim(claim(a, 1, ClaimBasis::Force)));
    REQUIRE(f.world.set_crisis_claim(claim(c, 2, ClaimBasis::Marriage)));
    CHECK_FALSE(f.world.set_crisis_claim(claim(c, 1)));  // not a member of house 1
    Claim reserved = claim(c, 2);
    reserved.basis = static_cast<ClaimBasis>(5);  // Elective is reserved (E34)
    CHECK_FALSE(f.world.set_crisis_claim(reserved));
    CHECK(f.world.crisis_claims_of(DynastyId(1)) == std::vector<CharacterId>{a, b});
    CHECK(f.world.crisis_claims_of(DynastyId(2)) == std::vector<CharacterId>{c});
    CHECK(f.world.find_crisis_claim(a)->basis == ClaimBasis::Force);

    ClaimSupport support;
    support.house = DynastyId(3);
    support.claimant = a;
    support.since = today();
    REQUIRE(f.world.set_crisis_claim_support(support));
    support.claimant = c;  // one support per house: the second replaces the first
    REQUIRE(f.world.set_crisis_claim_support(support));
    CHECK(f.world.crisis().support.size() == 1);
    CHECK(f.world.find_crisis_claim_support(DynastyId(3))->claimant == c);
    support.claimant = f.emperor;  // presses no claim
    CHECK_FALSE(f.world.set_crisis_claim_support(support));

    // A withdrawn claim leaves the support row; it counts for nothing (section 6.3).
    REQUIRE(f.world.remove_crisis_claim(c));
    CHECK(f.world.crisis_claims_of(DynastyId(2)).empty());
    CHECK(f.world.find_crisis_claim_support(DynastyId(3)) != nullptr);
    pat::test::require_valid(f.world);
    REQUIRE(f.world.remove_crisis_claim_support(DynastyId(3)));
    CHECK_FALSE(f.world.remove_crisis_claim(c));
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: plots, members and the member index") {
    Fixture f;
    const CharacterId organizer = person(f.world, 1);
    const CharacterId candidate = person(f.world, 1);
    const CharacterId ally = person(f.world, 2);
    const CharacterId other = person(f.world, 2);

    Plot ready = plot_by(organizer, 1, candidate, f.emperor);
    ready.state = PlotState::Ready;
    CHECK_FALSE(f.world.add_crisis_plot(ready));  // a plot starts Forming
    CHECK_FALSE(f.world.add_crisis_plot(plot_by(organizer, 2, candidate, f.emperor)));  // not his house
    const auto id = f.world.add_crisis_plot(plot_by(organizer, 1, candidate, f.emperor));
    REQUIRE(id);
    CHECK(*id == 1);
    // The organizer is the first member.
    REQUIRE(f.world.crisis_plot_members(*id).size() == 1);
    CHECK(f.world.crisis_plot_members(*id)[0].role == PlotRole::Organizer);
    CHECK(f.world.crisis_plot_of(organizer) == *id);
    // One plot per organizer house, one plot per character.
    CHECK_FALSE(f.world.add_crisis_plot(plot_by(candidate, 1, candidate, f.emperor)));

    PlotMember joined = member(*id, ally, 2);
    joined.contrib = {24, 22, 0, 18, 0};
    REQUIRE(f.world.add_crisis_plot_member(joined));
    CHECK_FALSE(f.world.add_crisis_plot_member(joined));                      // already a member
    CHECK_FALSE(f.world.add_crisis_plot(plot_by(ally, 2, ally, f.emperor)));  // already in a plot
    PlotMember wrong = member(*id, other, 1);                                 // not of house 1
    CHECK_FALSE(f.world.add_crisis_plot_member(wrong));
    PlotMember organizer_role = member(*id, other, 2);
    organizer_role.role = PlotRole::Organizer;
    CHECK_FALSE(f.world.add_crisis_plot_member(organizer_role));
    CHECK(f.world.crisis_plot_of(ally) == *id);
    CHECK(f.world.find_crisis_plot_member(*id, ally)->contrib[3] == 18);

    // Contributions change; the identity of a member does not.
    joined.contrib[1] = 30;
    REQUIRE(f.world.update_crisis_plot_member(joined));
    joined.contrib[1] = -1;
    CHECK_FALSE(f.world.update_crisis_plot_member(joined));
    joined.contrib[1] = 30;
    joined.role = PlotRole::Organizer;
    CHECK_FALSE(f.world.update_crisis_plot_member(joined));

    // C-8: Ready needs the full preparation, Executing a decision.
    Plot row = *f.world.find_crisis_plot(*id);
    row.state = PlotState::Ready;
    row.readiness_x100 = 9999;
    CHECK_FALSE(f.world.update_crisis_plot(row));
    row.readiness_x100 = 10000;
    REQUIRE(f.world.update_crisis_plot(row));
    row.state = PlotState::Executing;
    CHECK_FALSE(f.world.update_crisis_plot(row));
    row.decision = today();
    row.known = kPlotKnown;
    REQUIRE(f.world.update_crisis_plot(row));
    row.organizer_char = candidate;  // the organizer does not change
    CHECK_FALSE(f.world.update_crisis_plot(row));
    pat::test::require_valid(f.world);

    // The organizer leaves only with the plot; ending the plot frees every member.
    CHECK_FALSE(f.world.remove_crisis_plot_member(*id, organizer));
    REQUIRE(f.world.remove_crisis_plot(*id));
    CHECK(f.world.crisis().members.empty());
    CHECK(f.world.crisis_plot_of(ally) == 0);
    CHECK_FALSE(f.world.remove_crisis_plot(*id));
    // Ids are never reused.
    const auto next = f.world.add_crisis_plot(plot_by(organizer, 1, candidate, f.emperor));
    REQUIRE(next);
    CHECK(*next == 2);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: a plot has at most twelve members") {
    Fixture f;
    const CharacterId organizer = person(f.world, 1);
    const auto id = f.world.add_crisis_plot(plot_by(organizer, 1, organizer, f.emperor));
    REQUIRE(id);
    for (std::size_t i = 1; i < kMaxMembersPerPlot; ++i) {
        REQUIRE(f.world.add_crisis_plot_member(member(*id, person(f.world, 2), 2)));
    }
    CHECK(f.world.crisis_plot_members(*id).size() == kMaxMembersPerPlot);
    CHECK_FALSE(f.world.add_crisis_plot_member(member(*id, person(f.world, 2), 2)));
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: denunciations, stances and the ring of outcomes") {
    Fixture f;
    const CharacterId plotter = person(f.world, 1);
    const auto plot = f.world.add_crisis_plot(plot_by(plotter, 1, plotter, f.emperor));
    REQUIRE(plot);

    // C-10: one unresolved denunciation per pair; the plot must have been handed out.
    const auto d = f.world.add_crisis_denunciation(denunciation(2, 1, *plot));
    REQUIRE(d);
    CHECK_FALSE(f.world.add_crisis_denunciation(denunciation(2, 1)));
    CHECK(f.world.add_crisis_denunciation(denunciation(1, 2)));  // the other direction
    CHECK_FALSE(f.world.add_crisis_denunciation(denunciation(3, 3)));
    CHECK_FALSE(f.world.add_crisis_denunciation(denunciation(3, 1, 9)));
    Denunciation early = denunciation(3, 1);
    early.resolve_on = today() - 1;
    CHECK_FALSE(f.world.add_crisis_denunciation(early));
    REQUIRE(f.world.remove_crisis_denunciation(*d));
    CHECK(f.world.add_crisis_denunciation(denunciation(2, 1)));
    CHECK(f.world.find_crisis_denunciation(*d) == nullptr);

    // C-11: Rebel is not assigned in M1.
    StanceRow stance;
    stance.dynasty = DynastyId(2);
    stance.stance = Stance::Plotter;
    stance.loyalty_x100 = -4000;
    stance.since = today();
    REQUIRE(f.world.set_crisis_stance(stance));
    stance.stance = Stance::Rebel;
    CHECK_FALSE(f.world.set_crisis_stance(stance));
    stance.stance = Stance::Loyalist;
    stance.loyalty_x100 = -10001;
    CHECK_FALSE(f.world.set_crisis_stance(stance));
    CHECK(f.world.find_crisis_stance(DynastyId(2))->stance == Stance::Plotter);
    REQUIRE(f.world.remove_crisis_stance(DynastyId(2)));

    // C-15: one outcome per plot; an exposure has no roll; a failure has a severity.
    CoupLogEntry exposed = outcome(*plot, CoupOutcome::PlotExposed, plotter, f.emperor);
    exposed.roll = 5;
    CHECK_FALSE(f.world.append_crisis_coup_log(exposed));
    exposed.roll = 0;
    REQUIRE(f.world.append_crisis_coup_log(exposed) == 1U);
    CHECK_FALSE(f.world.append_crisis_coup_log(outcome(*plot, CoupOutcome::Success, plotter, f.emperor)));
    CHECK_FALSE(f.world.append_crisis_coup_log(outcome(5, CoupOutcome::Success, plotter, f.emperor)));
    REQUIRE(f.world.remove_crisis_plot(*plot));
    pat::test::require_valid(f.world);

    // The ring keeps the last 32 outcomes.
    for (int i = 0; i < 40; ++i) {
        const CharacterId organizer = person(f.world, 3);
        const auto id = f.world.add_crisis_plot(plot_by(organizer, 3, organizer, f.emperor));
        REQUIRE(id);
        CoupLogEntry failed = outcome(*id, CoupOutcome::Failed, organizer, f.emperor);
        failed.severity = 0;
        CHECK_FALSE(f.world.append_crisis_coup_log(failed));
        failed.severity = 1;
        REQUIRE(f.world.append_crisis_coup_log(failed));
        REQUIRE(f.world.remove_crisis_plot(*id));
    }
    CHECK(f.world.crisis().coup_log.size() == kCoupLogRing);
    CHECK(f.world.crisis().coup_log.front().seq == 10);
    CHECK(f.world.crisis().realm.next_log_seq == 42);
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: a dead emperor, member or claimant is allowed for one day only (section 6.3)") {
    Fixture f;
    const CharacterId organizer = person(f.world, 1);
    const CharacterId ally = person(f.world, 2);
    const CharacterId claimant = person(f.world, 3);
    const auto plot = f.world.add_crisis_plot(plot_by(organizer, 1, organizer, f.emperor));
    REQUIRE(plot);
    REQUIRE(f.world.add_crisis_plot_member(member(*plot, ally, 2)));
    REQUIRE(f.world.set_crisis_claim(claim(claimant, 3)));

    REQUIRE(f.world.die(f.emperor, CauseOfDeath::OldAge));
    REQUIRE(f.world.die(ally, CauseOfDeath::Illness));
    REQUIRE(f.world.die(claimant, CauseOfDeath::Illness));
    pat::test::require_valid(f.world);  // the death changes nothing in the tables
    CHECK(f.world.crisis().realm.emperor == f.emperor);
    CHECK(f.world.crisis_plot_of(ally) == *plot);
    (void)f.world.advance_day();
    pat::test::require_valid(f.world);
    (void)f.world.advance_day();
    CHECK(has_problem(f.world, "C-2"));
    CHECK(has_problem(f.world, "C-6"));
    CHECK(has_problem(f.world, "C-9"));

    // The reactions of crisis.holders (section 6.3) restore the invariants.
    REQUIRE(f.world.remove_crisis_plot_member(*plot, ally));
    REQUIRE(f.world.remove_crisis_claim(claimant));
    Realm vacant = f.world.crisis().realm;
    vacant.emperor = CharacterId{};
    vacant.interregnum_since = f.world.today();
    vacant.interregnum_until = f.world.today() + 90;
    vacant.interregnum_reason = InterregnumReason::NoHeir;
    vacant.phase = 3;
    vacant.max_phase = 3;
    REQUIRE(f.world.set_crisis_realm(vacant));
    pat::test::require_valid(f.world);
}

TEST_CASE("crisis: the rule-dependent invariants") {
    Fixture f;
    CrisisRules rules = CrisisRules::defaults();
    require_rule_valid(f.world, rules);

    // C-3: base + contributions = stability (clamped), once a recalculation has run.
    Realm row = f.world.crisis().realm;
    row.last_calc = today();
    row.contrib_x100 = {-300, -200, 0, 100, 0, 0, 0, 200, 0};
    row.stability_x100 = 5000 - 200;
    REQUIRE(f.world.set_crisis_realm(row));
    require_rule_valid(f.world, rules);
    row.stability_x100 = 4900;
    REQUIRE(f.world.set_crisis_realm(row));
    CHECK_FALSE(check_crisis_invariants(f.world, rules).empty());
    row.contrib_x100 = {-9000, -9000, 0, 0, 0, 0, 0, 0, 0};
    row.stability_x100 = 0;  // clamped
    REQUIRE(f.world.set_crisis_realm(row));
    require_rule_valid(f.world, rules);

    // The agenda: taxes go down to -2, war does not.
    row.agenda[0] = {static_cast<std::uint8_t>(ProjectKind::Taxes), -2, today(), 0};
    REQUIRE(f.world.set_crisis_realm(row));
    require_rule_valid(f.world, rules);
    row.agenda[0].project = static_cast<std::uint8_t>(ProjectKind::War);
    REQUIRE(f.world.set_crisis_realm(row));
    CHECK_FALSE(check_crisis_invariants(f.world, rules).empty());
    row.agenda[0] = {};
    REQUIRE(f.world.set_crisis_realm(row));

    // C-6, C-9: the balance bounds members per plot and claims per house.
    const CharacterId organizer = person(f.world, 1);
    const auto plot = f.world.add_crisis_plot(plot_by(organizer, 1, organizer, f.emperor));
    REQUIRE(plot);
    REQUIRE(f.world.add_crisis_plot_member(member(*plot, person(f.world, 2), 2)));
    REQUIRE(f.world.add_crisis_plot_member(member(*plot, person(f.world, 2), 2)));
    REQUIRE(f.world.set_crisis_claim(claim(person(f.world, 3), 3)));
    REQUIRE(f.world.set_crisis_claim(claim(person(f.world, 3), 3)));
    require_rule_valid(f.world, rules);
    rules.balance.plot_max_members = 2;
    rules.claims.basis_max_per_house = 1;
    const auto problems = check_crisis_invariants(f.world, rules);
    CHECK(std::ranges::any_of(problems, [](const std::string& p) { return p.starts_with("C-6"); }));
    CHECK(std::ranges::any_of(problems, [](const std::string& p) { return p.starts_with("C-9"); }));
}

// ---- model test ----------------------------------------------------------------------------------------

namespace {

/// A simplified model of the crisis tables: ordered maps of the rows by key.
struct Model {
    std::map<DynastyId, Suspicion> suspicion;
    std::map<CharacterId, Claim> claims;
    std::map<DynastyId, ClaimSupport> support;
    std::map<PlotId, Plot> plots;
    std::map<std::pair<PlotId, CharacterId>, PlotMember> members;
    std::map<DenunciationId, Denunciation> denunciations;
    std::map<DynastyId, StanceRow> stances;
    std::vector<CoupLogEntry> log;
    PlotId next_plot = 1;
    DenunciationId next_denunciation = 1;
    CoupLogSeq next_seq = 1;

    [[nodiscard]] PlotId plot_of(CharacterId character) const {
        for (const auto& [key, row] : members) {
            if (key.second == character) {
                return key.first;
            }
        }
        return 0;
    }
    [[nodiscard]] std::size_t members_of(PlotId plot) const {
        return static_cast<std::size_t>(
            std::ranges::count_if(members, [plot](const auto& entry) { return entry.first.first == plot; }));
    }
};

template <class Map>
void require_rows(const Map& model, const auto& rows) {
    REQUIRE(rows.size() == model.size());
    std::size_t i = 0;
    for (const auto& [key, row] : model) {
        CHECK(rows[i++] == row);
    }
}

void require_matches(const World& world, const Model& model) {
    const State& s = world.crisis();
    require_rows(model.suspicion, s.suspicion);
    require_rows(model.claims, s.claims);
    require_rows(model.support, s.support);
    require_rows(model.plots, s.plots);
    require_rows(model.members, s.members);
    require_rows(model.denunciations, s.denunciations);
    require_rows(model.stances, s.stances);
    CHECK(s.coup_log == model.log);
    CHECK(s.realm.next_plot_id == model.next_plot);
    CHECK(s.realm.next_denunciation_id == model.next_denunciation);
    CHECK(s.realm.next_log_seq == model.next_seq);
    for (std::uint32_t d = 0; d < kDynasties; ++d) {
        std::vector<CharacterId> claimants;
        for (const auto& [id, row] : model.claims) {
            if (row.house == DynastyId(d)) {
                claimants.push_back(id);
            }
        }
        CHECK(world.crisis_claims_of(DynastyId(d)) == claimants);
    }
}

}  // namespace

TEST_CASE("crisis: random sequences of writes agree with a simplified model") {
    for (std::uint64_t seed = 1; seed <= 6; ++seed) {
        CAPTURE(seed);
        Fixture f;
        World& world = f.world;
        Model model;
        pat::core::Pcg32 rng(seed, 1703);
        const auto pick = [&rng](std::uint32_t n) { return rng.next_u32() % n; };
        std::vector<CharacterId> people;
        for (std::uint32_t i = 0; i < 16; ++i) {
            people.push_back(person(world, i % kDynasties));
        }
        const auto dynasty_of = [&](CharacterId id) { return world.characters().dynasty[id.index()]; };
        const auto any_person = [&] { return people[pick(static_cast<std::uint32_t>(people.size()))]; };

        for (int step = 0; step < 500; ++step) {
            switch (pick(11)) {
                case 0: {  // suspicion
                    Suspicion row;
                    row.dynasty = DynastyId(pick(kDynasties));
                    row.value_x100 = pick(3) == 0 ? 0 : static_cast<std::int32_t>(pick(10001));
                    row.band = row.value_x100 == 0 ? 0 : static_cast<std::uint8_t>(pick(4));
                    row.since = today();
                    REQUIRE(world.set_crisis_suspicion(row));
                    if (row.value_x100 == 0 && row.band == 0) {
                        model.suspicion.erase(row.dynasty);
                    } else {
                        model.suspicion[row.dynasty] = row;
                    }
                    break;
                }
                case 1: {  // press or withdraw a claim
                    const CharacterId who = any_person();
                    if (pick(3) == 0) {
                        CHECK(world.remove_crisis_claim(who) == (model.claims.erase(who) == 1));
                        break;
                    }
                    Claim row = claim(who, dynasty_of(who).value(), static_cast<ClaimBasis>(1 + pick(4)));
                    const bool ok = world.is_alive(who) &&
                                    (model.claims.contains(who) || model.claims.size() < kMaxClaims);
                    REQUIRE(world.set_crisis_claim(row) == ok);
                    if (ok) {
                        model.claims[who] = row;
                    }
                    break;
                }
                case 2: {  // support or drop support
                    const DynastyId house(pick(kDynasties));
                    if (pick(3) == 0) {
                        CHECK(world.remove_crisis_claim_support(house) == (model.support.erase(house) == 1));
                        break;
                    }
                    ClaimSupport row;
                    row.house = house;
                    row.claimant = any_person();
                    row.since = today();
                    const bool ok = model.claims.contains(row.claimant);
                    REQUIRE(world.set_crisis_claim_support(row) == ok);
                    if (ok) {
                        model.support[house] = row;
                    }
                    break;
                }
                case 3: {  // start a plot
                    const CharacterId organizer = any_person();
                    const DynastyId house = dynasty_of(organizer);
                    Plot row = plot_by(organizer, house.value(), any_person(), f.emperor);
                    const bool house_free = std::ranges::none_of(
                        model.plots, [&](const auto& entry) { return entry.second.organizer == house; });
                    const bool ok = world.is_alive(organizer) && world.is_alive(row.candidate) &&
                                    model.plot_of(organizer) == 0 && house_free &&
                                    model.plots.size() < kMaxPlots;
                    const auto id = world.add_crisis_plot(row);
                    REQUIRE(id.has_value() == ok);
                    if (ok) {
                        row.id = model.next_plot++;
                        CHECK(*id == row.id);
                        model.plots[row.id] = row;
                        PlotMember first = member(row.id, organizer, house.value());
                        first.role = PlotRole::Organizer;
                        model.members[{row.id, organizer}] = first;
                    }
                    break;
                }
                case 4: {  // advance a plot
                    if (model.plots.empty()) {
                        break;
                    }
                    auto entry = model.plots.begin();
                    std::advance(entry, pick(static_cast<std::uint32_t>(model.plots.size())));
                    Plot row = entry->second;
                    row.state = static_cast<PlotState>(1 + pick(3));
                    row.readiness_x100 =
                        row.state == PlotState::Forming ? static_cast<std::int32_t>(pick(10001)) : 10000;
                    row.decision = row.state == PlotState::Executing ? today() : kNoDate;
                    row.exposure_x100 = static_cast<std::int32_t>(pick(10001));
                    REQUIRE(world.update_crisis_plot(row));  // a death of today is allowed (section 6.3)
                    entry->second = row;
                    break;
                }
                case 5: {  // end a plot (maybe a missing id)
                    const PlotId id = 1 + pick(model.next_plot);
                    const bool ok = model.plots.erase(id) == 1;
                    CHECK(world.remove_crisis_plot(id) == ok);
                    std::erase_if(model.members, [id](const auto& entry) { return entry.first.first == id; });
                    break;
                }
                case 6: {  // join, contribute or leave
                    if (model.plots.empty()) {
                        break;
                    }
                    auto entry = model.plots.begin();
                    std::advance(entry, pick(static_cast<std::uint32_t>(model.plots.size())));
                    const PlotId plot = entry->first;
                    const CharacterId who = any_person();
                    const auto key = std::pair{plot, who};
                    const std::uint32_t action = pick(3);
                    if (action == 0) {
                        PlotMember row = member(plot, who, dynasty_of(who).value());
                        const bool ok = world.is_alive(who) && model.plot_of(who) == 0 &&
                                        model.members_of(plot) < kMaxMembersPerPlot;
                        REQUIRE(world.add_crisis_plot_member(row) == ok);
                        if (ok) {
                            model.members[key] = row;
                        }
                    } else if (action == 1) {
                        const auto found = model.members.find(key);
                        PlotMember row = found == model.members.end() ? member(plot, who, 0) : found->second;
                        row.contrib[pick(5)] = static_cast<std::int16_t>(pick(30));
                        const bool ok =
                            found != model.members.end();  // the day does not advance: the dead stay valid
                        REQUIRE(world.update_crisis_plot_member(row) == ok);
                        if (ok) {
                            found->second = row;
                        }
                    } else {
                        const auto found = model.members.find(key);
                        const bool ok =
                            found != model.members.end() && found->second.role == PlotRole::Member;
                        REQUIRE(world.remove_crisis_plot_member(plot, who) == ok);
                        if (ok) {
                            model.members.erase(found);
                        }
                    }
                    break;
                }
                case 7: {  // denounce or resolve
                    if (pick(3) == 0) {
                        const DenunciationId id = 1 + pick(model.next_denunciation);
                        CHECK(world.remove_crisis_denunciation(id) == (model.denunciations.erase(id) == 1));
                        break;
                    }
                    Denunciation row =
                        denunciation(pick(kDynasties), pick(kDynasties), pick(model.next_plot));
                    const bool dup = std::ranges::any_of(model.denunciations, [&](const auto& entry) {
                        return entry.second.denouncer == row.denouncer && entry.second.accused == row.accused;
                    });
                    const bool ok = row.denouncer != row.accused && !dup &&
                                    model.denunciations.size() < kMaxDenunciations;
                    const auto id = world.add_crisis_denunciation(row);
                    REQUIRE(id.has_value() == ok);
                    if (ok) {
                        row.id = model.next_denunciation++;
                        model.denunciations[row.id] = row;
                    }
                    break;
                }
                case 8: {  // stance
                    StanceRow row;
                    row.dynasty = DynastyId(pick(kDynasties));
                    if (pick(4) == 0) {
                        CHECK(world.remove_crisis_stance(row.dynasty) ==
                              (model.stances.erase(row.dynasty) == 1));
                        break;
                    }
                    row.stance = static_cast<Stance>(1 + pick(3));
                    row.loyalty_x100 = static_cast<std::int32_t>(pick(20001)) - 10000;
                    row.since = today();
                    REQUIRE(world.set_crisis_stance(row));
                    model.stances[row.dynasty] = row;
                    break;
                }
                case 9: {  // log an outcome of a handed-out plot
                    if (model.next_plot == 1) {
                        break;
                    }
                    const PlotId plot = 1 + pick(model.next_plot - 1);
                    CoupLogEntry row =
                        outcome(plot, static_cast<CoupOutcome>(1 + pick(4)), any_person(), f.emperor);
                    const bool ok =
                        std::ranges::none_of(model.log, [plot](const auto& e) { return e.plot == plot; });
                    const auto seq = world.append_crisis_coup_log(row);
                    REQUIRE(seq.has_value() == ok);
                    if (ok) {
                        row.seq = model.next_seq++;
                        if (model.log.size() >= kCoupLogRing) {
                            model.log.erase(model.log.begin());
                        }
                        model.log.push_back(row);
                    }
                    break;
                }
                default: {  // a death: the tables do not change (section 6.3), the day advances later
                    const CharacterId victim = any_person();
                    if (world.is_alive(victim) && pick(4) == 0) {
                        REQUIRE(world.die(victim, CauseOfDeath::Illness));
                    }
                    break;
                }
            }
            require_matches(world, model);
            pat::test::require_valid(world);
        }
        // Indexes rebuilt from scratch equal the incrementally kept ones (C-14 in the invariants).
        World copy = world;
        copy.rebuild_crisis_indexes();
        pat::test::require_valid(copy);
    }
}

// E12-T05 reuses the storage fixture above and the same command/simulation boundary as a live game.
TEST_CASE("crisis stability: all eight weighted inputs and exact additive explanations") {
    auto rules = CrisisRules::defaults();
    Realm realm;
    realm.stability_x100 = 5000;
    realm.authority_x100 = 8000;
    realm.war_fatigue_x100 = 4000;
    realm.church_conflict_x100 = 5000;
    realm.purge_heat_x100 = 1000;
    RealmAggregates a;
    a.tax_above_default_x100 = 100;
    a.bankrupt_share_pm = 250;
    a.short_money_quotas = 2;
    a.crown_deficit = true;
    a.recruit_above_default_x100 = 100;
    a.short_recruit_share_pm = 500;
    a.mood_x100 = -2000;
    a.known_plots = 1;
    a.politics = {250, 1};
    a.clarity_x100 = 8000;
    a.clarity_reason = StabilityReason::HeirLawful;
    economy::Breakdown explanation;
    std::array<economy::Breakdown, kComponentCount> components;
    const auto result = calculate_stability(realm, rules, a, &explanation, &components);
    CHECK(result == calculate_stability(realm, rules, a));
    CHECK(result.input_x100 ==
          std::array<std::int32_t, 8>{-6700, -4000, -4500, -3000, -900, -5000, 6000, 6000});
    const auto weights = rules.component_weights();
    for (std::size_t i = 0; i < kComponentCount; ++i) {
        CHECK(result.target_x100[i] == result.input_x100[i] * weights[i] / 1000);
        CHECK(components[i].is_consistent());
        CHECK(components[i].root().code == 17000 + 10 * i);
    }
    CHECK(result.reason[0] == static_cast<std::uint16_t>(StabilityReason::TaxesHeavy));
    CHECK(explanation.is_consistent());
    CHECK(explanation.root().code == 16100);
    for (std::size_t i = 0; i < explanation.size(); ++i) {
        CHECK_FALSE(crisis::term_key(explanation.node(static_cast<economy::NodeIndex>(i)).code).empty());
    }
    for (const auto& tree : components) {
        for (std::size_t i = 0; i < tree.size(); ++i) {
            CHECK_FALSE(crisis::term_key(tree.node(static_cast<economy::NodeIndex>(i)).code).empty());
        }
    }
    CHECK(result.delta_x100 == -500);
    CHECK(result.stability_x100 == 4500);
    CHECK(std::accumulate(result.contrib_x100.begin(), result.contrib_x100.end(), 5000) == 4500);
}

TEST_CASE("crisis stability: exact inertia with cancellation, ties and recovery from both bounds") {
    auto rules = CrisisRules::defaults();
    rules.balance.components_court_base = 0;
    Realm realm;
    realm.stability_x100 = 5000;
    realm.authority_x100 = 5000;
    RealmAggregates a;
    SUBCASE("large opposite movements cancel without slowing the total") {
        realm.contrib_x100[0] = 9000;
        realm.contrib_x100[1] = -9000;
        const auto result = calculate_stability(realm, rules, a);
        CHECK(result.contrib_x100 == std::array<std::int32_t, kStabilitySlots>{});
        CHECK(result.delta_x100 == 0);
    }
    SUBCASE("unequal mixed movements keep the capped sum exactly") {
        realm.contrib_x100 = {333, -77, 111, -111, 77, -333, 0, 0, 0};
        a.tax_above_default_x100 = 200;
        a.mood_x100 = -10000;
        const auto result = calculate_stability(realm, rules, a);
        CHECK(result.delta_x100 == -500);
        CHECK(std::accumulate(result.contrib_x100.begin(), result.contrib_x100.end(), 0) == -500);
        CHECK(result == calculate_stability(realm, rules, a));
    }
    SUBCASE("zero recovers on a positive input") {
        rules.balance.stability_base = 0;
        realm.stability_x100 = 0;
        realm.band = 3;
        a.mood_x100 = 10000;
        const auto result = calculate_stability(realm, rules, a);
        CHECK(result.stability_x100 == 500);
    }
    SUBCASE("one hundred recovers on a negative input") {
        rules.balance.stability_base = 100;
        realm.stability_x100 = 10000;
        a.mood_x100 = -10000;
        const auto result = calculate_stability(realm, rules, a);
        CHECK(result.stability_x100 == 9500);
    }
    SUBCASE("legacy decays, snaps and remains part of the smoothed sum") {
        realm.target_x100[kLegacySlot] = -1000;
        realm.contrib_x100[kLegacySlot] = -1000;
        realm.stability_x100 = 4000;
        CHECK(calculate_stability(realm, rules, a).target_x100[kLegacySlot] == -960);
        realm.target_x100[kLegacySlot] = -51;
        CHECK(calculate_stability(realm, rules, a).target_x100[kLegacySlot] == 0);
    }
    SUBCASE("clamping preserves the breakdown sum including fractional raw rounding") {
        rules.balance.stability_base = 100;
        realm.stability_x100 = 10000;
        a.mood_x100 = 3333;
        economy::Breakdown explanation;
        const auto result = calculate_stability(realm, rules, a, &explanation);
        CHECK(result.stability_x100 == 10000);
        CHECK(explanation.is_consistent());
        CHECK(explanation.find(16111) != economy::kNoNode);
    }
}

TEST_CASE("crisis stability: hysteresis applies to data thresholds at hundredth precision") {
    auto rules = CrisisRules::defaults();
    rules.balance.components_court_base = 0;
    Realm realm;
    realm.authority_x100 = 5000;
    realm.stability_x100 = 5000;
    RealmAggregates a;
    realm.band = 0;
    CHECK(calculate_stability(realm, rules, a).band == 1);
    realm.band = 2;
    CHECK(calculate_stability(realm, rules, a).band == 2);
    rules.balance.stability_base = 53;
    realm.stability_x100 = 5300;
    const auto upward = calculate_stability(realm, rules, a);
    CHECK(upward.band == 1);
    CHECK(upward.crossed == 1);
    rules.balance.stability_base = 30;
    realm.stability_x100 = 3000;
    realm.band = 2;
    CHECK(calculate_stability(realm, rules, a).band == 2);
}

namespace {
class TestPoliticalSource final : public PoliticalSource {
public:
    PoliticalInputs collect(const World& world, CharacterId) const override {
        // Deterministic fixture over persisted state, not a second implementation of T08/E10-T15.
        return {world.crisis().realm.external_pressure_x100 / 10,
                static_cast<std::int32_t>(world.crisis().claims.size())};
    }
};

Simulation stability_simulation(World world, std::shared_ptr<const PoliticalSource> source = {}) {
    Simulation simulation(std::move(world));
    install_monthly_system(simulation,
                           std::make_shared<CrisisRules>(CrisisRules::defaults()),
                           std::make_shared<economy::EconomyRules>(economy::EconomyRules::defaults()),
                           std::make_shared<SuccessionRules>(SuccessionRules::defaults()),
                           std::move(source));
    return simulation;
}
}  // namespace

TEST_CASE("crisis stability: aggregates react to economy policies, mood, quota and appointed heir") {
    Fixture f;
    const auto rules = CrisisRules::defaults();
    const auto economy = economy::EconomyRules::defaults();
    const auto succession = SuccessionRules::defaults();
    REQUIRE(f.world.enable_economy(DynastyId(0)));
    economy::bind_policy_levels(f.world, economy);
    const auto baseline = collect_realm_aggregates(f.world, rules, economy, succession);
    CHECK(baseline.tax_above_default_x100 == 0);
    CHECK(baseline.recruit_above_default_x100 == 0);
    REQUIRE(f.world.set_dynasty_tax_policy(DynastyId(0),
                                           static_cast<std::uint8_t>(economy.tax.default_level + 1)));
    REQUIRE(f.world.set_dynasty_recruit_policy(DynastyId(0),
                                               static_cast<std::uint8_t>(economy.recruit.default_level + 1)));
    auto columns = f.world.economy_columns_mut();
    std::fill(columns.mood.begin(), columns.mood.end(), Fixed32::from_int(-20));
    const auto changed = collect_realm_aggregates(f.world, rules, economy, succession);
    CHECK(changed.tax_above_default_x100 == 25);
    CHECK(changed.recruit_above_default_x100 == 25);
    CHECK(changed.mood_x100 == -2000);
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::crown(), -1));
    CHECK(collect_realm_aggregates(f.world, rules, economy, succession).crown_deficit);
    REQUIRE(f.world
                .set_quota(DynastyId(1),
                           economy::QuotaKind::Money,
                           100,
                           Date::from_ymd(1703, 5, 1),
                           Date::from_ymd(1703, 6, 1))
                .has_value());
    REQUIRE(f.world
                .set_quota(DynastyId(1),
                           economy::QuotaKind::Recruits,
                           100,
                           Date::from_ymd(1703, 5, 1),
                           Date::from_ymd(1703, 6, 1))
                .has_value());
    for (int day = 0; day < 12; ++day) {
        (void)f.world.advance_day();
    }
    (void)f.world.settle_quotas(0, f.world.today());
    const auto quotas = collect_realm_aggregates(f.world, rules, economy, succession);
    CHECK(quotas.short_money_quotas == 1);
    CHECK(quotas.short_recruit_share_pm == 1000);
    CHECK(quotas.quota_cursor > 0);
    REQUIRE(f.world.set_dynasty_head(DynastyId(0), f.emperor));
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1680, 1, 1);
    init.father = f.emperor;
    const auto heir = f.world.create_character(init);
    REQUIRE(heir.valid());
    f.world.set_dynasty_succession_law(DynastyId(0), SuccessionLaw::Appointment);
    REQUIRE(f.world.set_family_succession({DynastyId(0), heir, {}, kNoDate}));
    CHECK(collect_realm_aggregates(f.world, rules, economy, succession).clarity_x100 == 10000);
    REQUIRE(f.world.clear_family_succession(DynastyId(0)));
    CHECK(collect_realm_aggregates(f.world, rules, economy, succession).clarity_x100 < 10000);
}

TEST_CASE("crisis authority: balance terms and clamps have an additive explanation") {
    Fixture f;
    auto rules = CrisisRules::defaults();
    rules.balance.emperor_authority_base = 70;
    rules.balance.emperor_authority_pull_pm = 100;
    rules.balance.emperor_authority_heavy_x100 = -425;
    auto realm = f.world.crisis().realm;
    realm.illness = Illness::Grave;
    REQUIRE(f.world.set_crisis_realm(realm));

    economy::Breakdown explanation;
    CHECK(calculate_authority(f.world, rules, 225, &explanation).authority_x100 == 5900);
    CHECK(calculate_authority(f.world, rules, 225).authority_x100 == 5900);
    CHECK(explanation.root().code == 16120);
    CHECK(explanation.root().unit == economy::Unit::Points);
    CHECK(explanation.total() == Fixed32::from_int(-1).raw());
    REQUIRE(explanation.size() >= 5);
    CHECK(explanation.node(1).code == 16121);
    CHECK(explanation.node(1).value == Fixed32::from_int(1).raw());
    CHECK(explanation.node(2).code == 16122);
    CHECK(explanation.node(2).value == Fixed32::from_ratio(-425, 100).raw());
    CHECK(explanation.node(3).code == 16123);
    CHECK(explanation.node(3).value == 0);
    CHECK(explanation.node(4).code == 16124);
    CHECK(explanation.node(4).value == Fixed32::from_ratio(225, 100).raw());
    CHECK(explanation.is_consistent());

    CHECK(calculate_authority(f.world, rules, -7000, &explanation).authority_x100 == 0);
    CHECK(explanation.total() == Fixed32::from_int(-60).raw());
    CHECK(explanation.find(16125) != economy::kNoNode);
    CHECK(explanation.is_consistent());
    CHECK(calculate_authority(f.world, rules, 5000, &explanation).authority_x100 == 10000);
    CHECK(explanation.total() == Fixed32::from_int(40).raw());
    CHECK(explanation.find(16125) != economy::kNoNode);
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis authority: monthly stability uses illness and consumes the sampled riots once") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;  // Base stability with zero starting contributions.
    realm.illness = Illness::Unwell;
    REQUIRE(f.world.set_crisis_realm(realm));
    REQUIRE(f.world.enable_economy(DynastyId(0)));
    const auto first = f.world.log_incident(economy::IncidentKind::Riot, ProvinceId(0), {}, 0);
    REQUIRE(first.has_value());
    CHECK(*first == 0);
    const auto one = calculate_authority(f.world, CrisisRules::defaults());
    CHECK(one.incident_cursor == 1);
    CHECK(one.authority_x100 == 5810);  // -1.50 for illness and -0.40 for the first incident.
    for (int i = 1; i < 9; ++i) {
        REQUIRE(f.world.log_incident(economy::IncidentKind::Riot, ProvinceId(0), {}, 0).has_value());
    }
    const auto cutoff = f.world.log_incident(economy::IncidentKind::Bankruptcy, {}, {}, 0);
    REQUIRE(cutoff.has_value());
    auto simulation = stability_simulation(f.world);
    simulation.run_days(12);
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto command = simulation.pending_internal()[0];
    const auto& monthly = std::get<cmd::SetRealmState>(command.payload);
    CHECK(monthly.authority_x100 == 5550);  // -1.50 for illness, -3.00 capped riot penalty.
    CHECK(monthly.target_x100[static_cast<std::size_t>(Component::Authority)] == 55);
    CHECK(monthly.incident_cursor == *cutoff + 1);
    CHECK(simulation.world().crisis().realm.authority_x100 == 6000);

    auto world = simulation.world();
    const auto late_riot = world.log_incident(economy::IncidentKind::Riot, ProvinceId(0), {}, 0);
    REQUIRE(late_riot.has_value());
    simulation.restore_state(std::move(world), {command});
    simulation.run_days(1);
    CHECK(simulation.world().crisis().realm.authority_x100 == 5550);
    CHECK(simulation.world().crisis().realm.incident_cursor == *cutoff + 1);
    simulation.run_days(30);
    CHECK(simulation.world().crisis().realm.authority_x100 ==
          5396);  // +0.36 pull, -1.50 illness, -0.40 riot.
    CHECK(simulation.world().crisis().realm.incident_cursor == *late_riot + 1);
}

TEST_CASE("crisis stability: normal monthly command path is deterministic and survives restore") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;
    realm.external_pressure_x100 = 5000;
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto source = std::make_shared<TestPoliticalSource>();
    auto a = stability_simulation(f.world, source);
    auto b = stability_simulation(f.world, source);
    a.run_days(12);  // June 1 queues a monthly command; it has not mutated the realm.
    CHECK(a.world().crisis().realm.last_calc == kNoDate);
    REQUIRE(a.pending_internal().size() == 1);
    const auto& queued = std::get<cmd::SetRealmState>(a.pending_internal()[0].payload);
    CHECK(queued.target_x100[4] < 0);  // nonzero opposition fixture
    pat::core::ByteWriter bytes;
    write_command(bytes, a.pending_internal()[0]);
    pat::core::ByteReader reader(bytes.data());
    Command restored_command;
    REQUIRE(read_command(reader, restored_command));
    CHECK(restored_command == a.pending_internal()[0]);
    const auto saved = pat::test::load_state(pat::test::state_bytes(a.world()));
    REQUIRE(saved.has_value());
    // Install systems on the fresh simulation before restoring a nonzero tick count.
    auto resumed = stability_simulation(f.world, source);
    resumed.restore_state(saved.value(),
                          std::vector<Command>(a.pending_internal().begin(), a.pending_internal().end()));
    a.run_days(33);
    resumed.run_days(33);
    b.run_days(45);
    CHECK(a.world().compute_hash() == b.world().compute_hash());
    CHECK(a.world().compute_hash() == resumed.world().compute_hash());
    std::size_t months = 0;
    for (const auto& entry : a.command_log().entries()) {
        if (std::holds_alternative<cmd::SetRealmState>(entry.command.payload)) {
            CHECK(entry.accepted());
            CHECK(entry.source == CommandSource::Internal);
            ++months;
        }
    }
    CHECK(months == 2);
    CHECK(check_crisis_invariants(a.world(), CrisisRules::defaults()).empty());
    const auto log = CommandLog::deserialize(a.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == a.command_log());
    pat::test::require_valid(a.world());
}

TEST_CASE("crisis stability: input commands clamp points, protect flags and reject external issuers") {
    Fixture f;
    CommandContent content;
    const auto rules = CrisisRules::defaults();
    content.crisis = &rules;
    for (std::uint8_t slot = 1; slot <= 4; ++slot) {
        Command command{{}, cmd::SetRealmInput{slot, 1, 9900}};
        REQUIRE(validate(f.world, command, content).has_value());
        apply(f.world, command, content);
        command.payload = cmd::SetRealmInput{slot, 2, 500};
        apply(f.world, command, content);
    }
    CHECK(f.world.crisis().realm.war_fatigue_x100 == 10000);
    CHECK(f.world.crisis().realm.church_conflict_x100 == 10000);
    CHECK(f.world.crisis().realm.external_pressure_x100 == 10000);
    CHECK(f.world.crisis().realm.authority_x100 == 10000);
    Command flags{{}, cmd::SetRealmInput{5, 1, kRealmAtWar | kRealmSovereignAway}};
    REQUIRE(validate(f.world, flags, content).has_value());
    apply(f.world, flags, content);
    flags.payload = cmd::SetRealmInput{6, 1, kRealmAtWar};
    apply(f.world, flags, content);
    CHECK(f.world.crisis().realm.flags == kRealmSovereignAway);
    CHECK_FALSE(validate(f.world, Command{{}, cmd::SetRealmInput{5, 2, 1}}, content));
    CHECK_FALSE(validate(f.world, Command{{}, cmd::SetRealmInput{5, 1, 4}}, content));
    CHECK_FALSE(validate(f.world, Command{DynastyId(0), cmd::SetRealmInput{}}, content));
    CommandLog log;
    const Command external{{}, cmd::SetRealmInput{}};
    CHECK(process_commands(f.world, {&external, 1}, CommandSource::External, log, content).rejected == 1);
    CHECK(log.entries()[0].outcome == Rejection::NotAuthorized);
}

TEST_CASE("crisis stability: disabled crisis emits nothing and preserves legacy world hashes") {
    World world = make_world();
    auto simulation = stability_simulation(world);
    Simulation control(world);
    simulation.run_days(45);
    control.run_days(45);
    CHECK(simulation.command_log().size() == 0);
    CHECK(simulation.world().compute_hash() == control.world().compute_hash());
}

TEST_CASE(
    "crisis stability: rejected monthly records cannot notify and accepted crossings produce action 111") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;
    REQUIRE(f.world.set_crisis_realm(realm));
    auto simulation = stability_simulation(f.world);
    simulation.run_days(12);
    REQUIRE(simulation.pending_internal().size() == 1);
    auto world = simulation.world();
    auto command = simulation.pending_internal()[0];
    const auto rules = CrisisRules::defaults();
    CommandContent content;
    content.crisis = &rules;
    CommandLog log;
    const auto original = std::get<cmd::SetRealmState>(command.payload);
    std::get<cmd::SetRealmState>(command.payload).stability_x100 += 1;
    CHECK(process_commands(world, {&command, 1}, CommandSource::Internal, log, content).rejected == 1);
    command.payload = original;
    CHECK(process_commands(world, {&command, 1}, CommandSource::External, log, content).rejected == 1);
    CHECK(process_commands(world, {&command, 1}, CommandSource::Internal, log, content).applied == 2);
    CHECK(world.crisis().realm.phase == 1);
    CHECK(process_commands(world, {&command, 1}, CommandSource::Internal, log, content).rejected == 1);
    events::Dispatcher dispatcher(std::make_shared<events::EventSet>(), events::Catalog::engine());
    dispatcher.run(world, log.entries());
    std::size_t crossings = 0;
    for (const auto& occurrence : dispatcher.occurrences()) {
        if (occurrence.action == events::action::kStabilityThreshold) {
            ++crossings;
        }
    }
    CHECK(crossings == 1);
}

TEST_CASE("crisis stability: earlier inputs survive the monthly boundary with armies on and off") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;
    REQUIRE(f.world.set_crisis_realm(realm));
    auto simulation = stability_simulation(f.world);
    simulation.run_days(12);
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto rules = CrisisRules::defaults();
    CommandContent content;
    content.crisis = &rules;
    const std::array commands{
        Command{{}, cmd::SetRealmInput{1, 1, 5500}},
        Command{{}, cmd::SetRealmInput{2, 1, 2400}},
        Command{{}, cmd::SetRealmInput{3, 1, 1800}},
        Command{{}, cmd::SetRealmInput{4, 1, 7200}},
        simulation.pending_internal()[0],
    };
    for (bool army_enabled : {false, true}) {
        auto world = simulation.world();
        if (army_enabled) {
            REQUIRE(world.enable_army(ProvinceId(0)));
        }
        CommandLog log;
        REQUIRE(process_commands(world, commands, CommandSource::Internal, log, content).applied ==
                commands.size() + 1);
        CHECK(std::holds_alternative<cmd::SetCrisisPhase>(log.entries().back().command.payload));
        const auto& updated = world.crisis().realm;
        CHECK(updated.war_fatigue_x100 == 5500);
        CHECK(updated.church_conflict_x100 == 2400);
        CHECK(updated.external_pressure_x100 == 1800);
        CHECK(updated.authority_x100 == 7200);  // Apply the event after the pull from the original base.
        CHECK(updated.last_calc == std::get<cmd::SetRealmState>(commands.back().payload).last_calc);
    }
}

TEST_CASE("crisis authority: a queued delta is clamped after monthly pull and illness") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;  // Base stability with zero starting contributions.
    realm.authority_x100 = 9900;
    realm.illness = Illness::Grave;
    REQUIRE(f.world.set_crisis_realm(realm));
    auto simulation = stability_simulation(f.world);
    simulation.run_days(12);
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto monthly = simulation.pending_internal()[0];
    simulation.restore_state(simulation.world(), {Command{{}, cmd::SetRealmInput{4, 2, 1000}}, monthly});

    REQUIRE(simulation.tick().internal_commands.applied == 3);
    CHECK(simulation.world().crisis().realm.phase == kCoupWindowPhase);
    const auto& updated = simulation.world().crisis().realm;
    CHECK(updated.authority_x100 == 10000);  // Clamp 9900 - 312 - 400 + 1000.
    CHECK(updated.target_x100[static_cast<std::size_t>(Component::Authority)] == 500);
}

namespace {

Simulation emperor_simulation(
    World world,
    EmperorDeathHandler on_death = [](const World&, TickContext&, CharacterId) {},
    SimulationConfig config = {}) {
    Simulation simulation(std::move(world), std::move(config));
    install_emperor_system(
        simulation, std::make_shared<CrisisRules>(CrisisRules::defaults()), std::move(on_death));
    return simulation;
}

void require_pending_illness(const Simulation& simulation, CharacterId emperor, Illness illness) {
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto* change = std::get_if<cmd::SetRealmState>(&simulation.pending_internal().front().payload);
    REQUIRE(change != nullptr);
    CHECK(change->kind == cmd::SetRealmState::kIllness);
    CHECK(change->emperor == emperor);
    CHECK(change->illness == illness);
}

}  // namespace

TEST_CASE("crisis emperor: effective health drives both illness thresholds and recovery") {
    Fixture f;
    auto traits = std::make_shared<TraitCatalog>();
    TraitDef sickly;
    sickly.id = 5;
    sickly.key = "sickly";
    sickly.name_key = "trait.sickly.name";
    sickly.desc_key = "trait.sickly.desc";
    sickly.attribute_modifiers[static_cast<std::size_t>(CharacterAttribute::Health)] = Fixed32::from_int(-5);
    traits->definitions.push_back(sickly);
    REQUIRE(validate(*traits).has_value());
    REQUIRE(f.world.set_character_traits(f.emperor, std::array<std::uint16_t, 1>{sickly.id}));
    auto simulation = emperor_simulation(f.world,
                                         [](const World&, TickContext&, CharacterId) {
                                             FAIL("a living emperor cannot be handed off for succession");
                                         },
                                         {.traits = traits});

    struct Step {
        int health_x100;
        Illness illness;
    };
    const Step steps[] = {
        {5000, Illness::Healthy},
        {4999, Illness::Unwell},
        {5799, Illness::Unwell},
        {3000, Illness::Unwell},
        {2999, Illness::Grave},
        {3799, Illness::Grave},
        {3800, Illness::Unwell},
        {5800, Illness::Healthy},
    };
    for (const Step step : steps) {
        CAPTURE(step.health_x100);
        const auto stored = Fixed32::from_ratio(step.health_x100, 100) + Fixed32::from_int(5);
        const auto previous = simulation.world().crisis().realm;
        const auto delta = stored - simulation.world().characters().health[f.emperor.index()];
        REQUIRE(simulation.submit({{}, cmd::AdjustHealth{f.emperor, delta}}));
        CHECK(simulation.tick().external_commands.applied == 1);
        CHECK(simulation.world().crisis().realm.illness == previous.illness);
        if (step.illness == previous.illness) {
            CHECK(simulation.pending_internal().empty());
            CHECK(simulation.world().crisis().realm.illness_since == previous.illness_since);
        } else {
            require_pending_illness(simulation, f.emperor, step.illness);
            const auto& tick = simulation.tick();
            const bool opens_window = step.illness == Illness::Grave && previous.phase < kCoupWindowPhase;
            CHECK(tick.internal_commands.applied == (opens_window ? 2U : 1U));
            CHECK(simulation.world().crisis().realm.illness == step.illness);
            CHECK(simulation.world().crisis().realm.illness_since ==
                  (step.illness == Illness::Healthy ? kNoDate : tick.date));
            CHECK(simulation.pending_internal().empty());
        }
    }
}

TEST_CASE("crisis emperor: the monthly contribution includes the illness queued by holders") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 5000;  // Base stability with zero starting contributions.
    realm.protect_until = kNoDate;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.world.set_character_health(f.emperor, Fixed32::from_int(60));
    auto simulation = emperor_simulation(f.world);
    install_monthly_system(simulation,
                           std::make_shared<CrisisRules>(CrisisRules::defaults()),
                           std::make_shared<economy::EconomyRules>(economy::EconomyRules::defaults()),
                           std::make_shared<SuccessionRules>(SuccessionRules::defaults()));
    simulation.run_days(11);
    REQUIRE(simulation.submit({{}, cmd::AdjustHealth{f.emperor, Fixed32::from_int(-31)}}));
    REQUIRE(simulation.tick().events.new_month);
    REQUIRE(simulation.pending_internal().size() == 2);
    const auto* monthly = std::get_if<cmd::SetRealmState>(&simulation.pending_internal().back().payload);
    REQUIRE(monthly != nullptr);
    constexpr auto authority_slot = static_cast<std::size_t>(Component::Authority);
    CHECK(monthly->authority_x100 == 5600);
    CHECK(monthly->target_x100[authority_slot] == 60);

    SUBCASE("the queued Grave stage still matches the emperor's health") {
        REQUIRE(simulation.tick().internal_commands.applied == 3);
        CHECK(simulation.world().crisis().realm.phase == kCoupWindowPhase);
        CHECK(simulation.world().crisis().realm.illness == Illness::Grave);
        CHECK(simulation.world().crisis().realm.authority_x100 == 5600);
    }
    SUBCASE("earlier treatment invalidates Grave before Monthly is applied and logged") {
        const auto pending = simulation.pending_internal();
        simulation.restore_state(
            simulation.world(),
            {Command{{}, cmd::AdjustHealth{f.emperor, Fixed32::from_int(40)}}, pending[0], pending[1]});

        REQUIRE(simulation.tick().internal_commands.applied == 3);
        CHECK(simulation.world().crisis().realm.phase == 1);
        const auto& updated = simulation.world().crisis().realm;
        CHECK(updated.illness == Illness::Healthy);
        CHECK(updated.authority_x100 == 6000);
        CHECK(updated.target_x100[authority_slot] == 100);
        const auto log = simulation.command_log().entries();
        REQUIRE(log.size() >= 2);
        CHECK(std::holds_alternative<cmd::SetCrisisPhase>(log.back().command.payload));
        const auto& entry = log[log.size() - 2];
        REQUIRE(entry.accepted());
        const auto* applied = std::get_if<cmd::SetRealmState>(&entry.command.payload);
        REQUIRE(applied != nullptr);
        CHECK(applied->authority_x100 == 6000);
        CHECK(applied->target_x100[authority_slot] == 100);
    }
}

TEST_CASE("crisis emperor: protection prevents grave illness and restores health on the month boundary") {
    Fixture f;
    auto realm = f.world.crisis().realm;
    realm.protect_until = Date::from_ymd(1703, 6, 3);
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto low = Fixed32::from_int(20);
    const auto floor = Fixed32::from_int(CrisisRules::defaults().balance.protect_health_floor);
    f.world.set_character_health(f.emperor, low);
    auto simulation = emperor_simulation(f.world);

    simulation.run_days(11);
    CHECK(simulation.world().today() == Date::from_ymd(1703, 5, 31));
    CHECK(simulation.world().crisis().realm.illness == Illness::Unwell);
    CHECK(simulation.world().characters().health[f.emperor.index()] == low);
    CHECK(simulation.pending_internal().empty());

    CHECK(simulation.tick().events.new_month);
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto* adjustment = std::get_if<cmd::AdjustHealth>(&simulation.pending_internal().front().payload);
    REQUIRE(adjustment != nullptr);
    CHECK(adjustment->character == f.emperor);
    CHECK(adjustment->delta == floor - low);
    CHECK(simulation.world().characters().health[f.emperor.index()] == low);
    CHECK(simulation.tick().internal_commands.applied == 1);
    CHECK(simulation.world().characters().health[f.emperor.index()] == floor);
    CHECK(simulation.world().crisis().realm.illness == Illness::Unwell);
    CHECK(simulation.pending_internal().empty());

    REQUIRE(simulation.submit({{}, cmd::AdjustHealth{f.emperor, low - floor}}));
    CHECK(simulation.tick().date == realm.protect_until);
    require_pending_illness(simulation, f.emperor, Illness::Grave);
    CHECK(simulation.tick().internal_commands.applied == 2);
    CHECK(simulation.world().crisis().realm.phase == kCoupWindowPhase);
    CHECK(simulation.world().crisis().realm.illness == Illness::Grave);
    CHECK(simulation.world().characters().health[f.emperor.index()] == low);
}

TEST_CASE("crisis emperor: warnings precede scripted death across save and replay") {
    Fixture f;
    const DynastyId player(1);
    REQUIRE(f.world.set_dynasty_head(player, person(f.world, player.value())));
    pat::test::start_game(f.world, player);
    f.world.set_character_health(f.emperor, Fixed32::from_int(49));
    const Date death_due = today() + 3;
    const Date death = death_due + 1;  // The due life event queues Die for the following tick.
    using Deaths = std::vector<std::pair<Date, CharacterId>>;
    const auto setup = [&](Deaths& deaths) {
        auto simulation = emperor_simulation(
            f.world, [&deaths](const World& world, TickContext& tick, CharacterId emperor) {
                CHECK_FALSE(world.is_alive(emperor));
                deaths.emplace_back(tick.date, emperor);
            });
        simulation.add_system(make_mortality_system(kDefaultDemography));
        return simulation;
    };
    Deaths original_deaths, loaded_deaths, replay_deaths;
    auto original = setup(original_deaths);
    CHECK(RealmEmperorSource{}.current(original.world()) == f.emperor);
    REQUIRE(original.submit({{}, cmd::PlanDeath{f.emperor, death_due}}));
    CHECK(original.tick().external_commands.applied == 1);
    require_pending_illness(original, f.emperor, Illness::Unwell);

    auto save = deserialize_save(serialize_save(original.world(), original.pending_internal()));
    REQUIRE(save.has_value());
    CHECK(std::ranges::equal(save.value().pending_internal, original.pending_internal()));
    auto loaded = setup(loaded_deaths);
    loaded.restore_state(std::move(save.value().world), std::move(save.value().pending_internal));

    for (auto* simulation : {&original, &loaded}) {
        REQUIRE(simulation->submit({{}, cmd::AdjustHealth{f.emperor, Fixed32::from_int(-20)}}));
        simulation->run_days(2);
        CHECK(simulation->world().crisis().realm.illness == Illness::Grave);
        CHECK(simulation->world().is_alive(f.emperor));
        const auto warnings =
            events::player_journal(simulation->world(), player, {.urgency = events::Urgency::Critical});
        REQUIRE(warnings.size() == 3);
        CHECK(warnings[0].key == events::event_key("journal.emperor_unwell"));
        CHECK(warnings[1].key == events::event_key("journal.emperor_grave"));
        CHECK(warnings[2].key == events::event_key(phase_text_key(kCoupWindowPhase)));
        CHECK(warnings[1].date == warnings[2].date);
        CHECK(warnings[0].date < warnings[1].date);
        CHECK(warnings[1].date < death);
        CHECK(events::autopause_pending(simulation->world()));
    }
    CHECK(original_deaths.empty());
    CHECK(loaded_deaths.empty());
    CHECK(original.world().compute_hash() == loaded.world().compute_hash());
    CHECK(original.tick().date == death);
    CHECK(loaded.tick().date == death);
    const Deaths expected_deaths{{death, f.emperor}};
    CHECK(original_deaths == expected_deaths);
    CHECK(loaded_deaths == expected_deaths);
    CHECK_FALSE(RealmEmperorSource{}.current(original.world()).valid());
    CHECK(original.world().compute_hash() == loaded.world().compute_hash());

    const auto log = CommandLog::deserialize(original.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == original.command_log());
    auto replay = setup(replay_deaths);
    while (replay.world().today() < death) {
        for (const auto& command : log.value().external_commands_on(replay.world().today() + 1)) {
            REQUIRE(replay.submit(command));
        }
        (void)replay.tick();
    }
    CHECK(replay.command_log() == original.command_log());
    CHECK(replay.world().compute_hash() == original.world().compute_hash());
    CHECK(replay_deaths == expected_deaths);

    // The T08 handler can pick up an unprocessed death even when the killing command is absent.
    auto just_dead = deserialize_save(serialize_save(original.world(), original.pending_internal()));
    REQUIRE(just_dead.has_value());
    loaded_deaths.clear();
    loaded.restore_state(std::move(just_dead.value().world), std::move(just_dead.value().pending_internal));
    CHECK(loaded.tick().date == death + 1);
    const Deaths resumed_deaths{{death + 1, f.emperor}};
    CHECK(loaded_deaths == resumed_deaths);
}

TEST_CASE("crisis emperor: a newly queued warning precedes death when mortality runs first") {
    Fixture f;
    const DynastyId player(1);
    REQUIRE(f.world.set_dynasty_head(player, person(f.world, player.value())));
    pat::test::start_game(f.world, player);
    f.world.set_character_health(f.emperor, Fixed32::from_int(69));
    Simulation simulation(f.world);
    simulation.add_system(make_mortality_system(kDefaultDemography));
    install_emperor_system(simulation,
                           std::make_shared<CrisisRules>(CrisisRules::defaults()),
                           [](const World&, TickContext&, CharacterId) {});

    const Date death_due = today() + 3;
    const Date death = death_due + 1;
    REQUIRE(simulation.submit({{}, cmd::PlanDeath{f.emperor, death_due}}));
    REQUIRE(simulation.tick().external_commands.applied == 1);
    simulation.run_days(1);
    REQUIRE(simulation.submit({{}, cmd::AdjustHealth{f.emperor, Fixed32::from_int(-40)}}));
    REQUIRE(simulation.tick().date == death_due);
    REQUIRE(simulation.world().is_alive(f.emperor));

    const auto log_start = simulation.command_log().size();
    REQUIRE(simulation.tick().date == death);
    const auto entries = simulation.command_log().entries().subspan(log_start);
    REQUIRE(entries.size() >= 3);
    REQUIRE(entries[0].accepted());
    const auto* illness = std::get_if<cmd::SetRealmState>(&entries[0].command.payload);
    REQUIRE(illness != nullptr);
    CHECK(illness->kind == cmd::SetRealmState::kIllness);
    CHECK(illness->illness == Illness::Grave);
    REQUIRE(entries[1].accepted());
    CHECK(std::holds_alternative<cmd::SetCrisisPhase>(entries[1].command.payload));
    REQUIRE(entries[2].accepted());
    const auto* died = std::get_if<cmd::Die>(&entries[2].command.payload);
    REQUIRE(died != nullptr);
    CHECK(died->character == f.emperor);
    CHECK_FALSE(simulation.world().is_alive(f.emperor));
    CHECK(simulation.world().characters().death_date[f.emperor.index()] == death);
    const auto warnings =
        events::player_journal(simulation.world(), player, {.urgency = events::Urgency::Critical});
    REQUIRE(warnings.size() == 2);
    CHECK(warnings[0].key == events::event_key("journal.emperor_grave"));
    CHECK(warnings[0].date == death);
    CHECK(warnings[1].key == events::event_key(phase_text_key(kCoupWindowPhase)));
    CHECK(warnings[1].date == death);
}

TEST_CASE("crisis emperor: a disabled realm emits no daily or monthly commands") {
    Fixture f;
    REQUIRE(f.world.set_crisis_realm({}));
    f.world.set_character_health(f.emperor, Fixed32::from_int(20));
    auto simulation = emperor_simulation(f.world);
    Simulation control(f.world);
    simulation.run_days(13);
    control.run_days(13);
    CHECK(simulation.pending_internal().empty());
    CHECK(simulation.command_log().size() == 0);
    CHECK(simulation.world().compute_hash() == control.world().compute_hash());
    CHECK_FALSE(RealmEmperorSource{}.current(simulation.world()).valid());
}

TEST_CASE("crisis emperor source: the first heir is selected by the configured E8 rules") {
    Fixture f;
    const DynastyId house(0);
    const RealmEmperorSource source;
    CHECK_FALSE(source.heir(f.world).valid());

    CharacterInit init;
    init.dynasty = house;
    init.sex = Sex::Female;
    init.birth_date = Date::from_ymd(1689, 1, 1);
    init.father = f.emperor;
    const auto daughter = f.world.create_character(init);
    REQUIRE(daughter.valid());

    CHECK(source.heir(f.world) == daughter);
    auto rules = SuccessionRules::defaults();
    rules.female_succession = FemaleSuccession::Never;
    CHECK_FALSE(source.heir(f.world, rules).valid());
}

TEST_CASE("crisis emperor source: only the sovereign's regent acts for the throne") {
    Fixture f;
    const DynastyId house(0);
    CharacterInit init;
    init.dynasty = house;
    init.birth_date = Date::from_ymd(1695, 1, 1);
    const auto ward = f.world.create_character(init);
    REQUIRE(ward.valid());
    REQUIRE(f.world.set_dynasty_head(house, ward));
    const auto regent = person(f.world, house.value());
    family::Regency regency;
    regency.dynasty = house;
    regency.ward = ward;
    regency.regent = regent;
    regency.kind = family::RegencyKind::Council;
    regency.started = today();
    REQUIRE(f.world.set_family_regency(regency));

    const RealmEmperorSource source;
    CHECK(source.actor(f.world) == f.emperor);
    auto realm = realm_with(ward);
    realm.reign_start = today();
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(source.current(f.world) == ward);
    CHECK(source.actor(f.world) == regent);

    realm.emperor = {};
    realm.interregnum_since = today();
    realm.interregnum_until = today() + 90;
    realm.interregnum_reason = InterregnumReason::NoHeir;
    realm.phase = kCoupWindowPhase;
    realm.max_phase = kCoupWindowPhase;
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK_FALSE(source.current(f.world).valid());
    CHECK_FALSE(source.actor(f.world).valid());
    CHECK_FALSE(source.heir(f.world).valid());
}

TEST_CASE("crisis emperor source: a minor outside the house headship needs an adult acting head") {
    Fixture f;
    const DynastyId house(0);
    CharacterInit init;
    init.dynasty = house;
    init.birth_date = Date::from_ymd(1695, 1, 1);
    const auto sovereign = f.world.create_character(init);
    const auto ward = f.world.create_character(init);
    REQUIRE(sovereign.valid());
    REQUIRE(ward.valid());

    const RealmEmperorSource source;
    REQUIRE(f.world.set_dynasty_head(house, f.emperor));
    auto realm = realm_with(sovereign);
    realm.reign_start = today();
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(source.current(f.world) == sovereign);
    CHECK(source.actor(f.world) == f.emperor);

    REQUIRE(f.world.set_dynasty_head(house, ward));
    CHECK_FALSE(source.actor(f.world).valid());

    family::Regency regency;
    regency.dynasty = house;
    regency.ward = ward;
    regency.regent = f.emperor;
    regency.kind = family::RegencyKind::Council;
    regency.started = today();
    REQUIRE(f.world.set_family_regency(regency));
    CHECK(source.actor(f.world) == f.emperor);

    regency.regent = {};
    regency.kind = family::RegencyKind::Imperial;
    REQUIRE(f.world.set_family_regency(regency));
    CHECK_FALSE(source.actor(f.world).valid());
}
