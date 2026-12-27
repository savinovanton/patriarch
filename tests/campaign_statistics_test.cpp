#include <doctest/doctest.h>

#include "../tools/simcli/campaign_statistics.hpp"
#include "../tools/simcli/house_statistics.hpp"
#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat;
using namespace sim::crisis;
using test::crisis_plot::Fixture;
}  // namespace

TEST_CASE("campaign statistics: include the start date, transient peaks, vacancies and both endpoints") {
    Fixture f;
    auto state = f.world.crisis();
    const auto emperor = state.realm.emperor;
    REQUIRE(emperor.valid());
    state.realm.phase = state.realm.max_phase = 1;
    state.realm.stability_x100 = 0;
    tools::CrisisSample sample;
    REQUIRE(sample.observe(state, 0));
    CHECK(sample.first_plots == -1);
    state.realm.max_phase = kCoupWindowPhase;
    REQUIRE(sample.observe(state, 1));
    CHECK(sample.first_plots == 1);
    CHECK(sample.first_window == 1);
    CHECK(sample.phase_days[1] == 2);
    CHECK(sample.phase_days[3] == 0);

    state.realm.phase = kCoupWindowPhase;
    state.realm.stability_x100 = kMaxPointsX100;
    state.realm.emperor = {};
    REQUIRE(sample.observe(state, 2));
    state.realm.emperor = emperor;
    state.realm.stability_x100 = 0;
    REQUIRE(sample.observe(state, 3));
    CHECK(sample.low == 0);
    CHECK(sample.high == kMaxPointsX100);
    CHECK(sample.phase_days[3] == 2);
    CHECK(sample.vacant_days == 1);
    CHECK(sample.occupied_window_days == 1);
    CHECK(sample.zero.days == 3);
    CHECK(sample.zero.longest == 2);
    CHECK(sample.zero.tail == 1);
    CHECK(sample.full.days == 1);
    CHECK(sample.full.longest == 1);
    CHECK(sample.full.tail == 0);

    tools::CrisisSample immediate;
    REQUIRE(immediate.observe(state, 0));
    CHECK(immediate.first_window == 0);
    state.realm.enabled = 0;
    CHECK_FALSE(immediate.observe(state, 1));
}

TEST_CASE("campaign statistics: an unresolved launch counts once and a rejected order never counts") {
    using namespace test::crisis_plot;
    const std::array<sim::LoggedCommand, 2> orders{{
        {kStart, sim::CommandSource::Internal, sim::Rejection::None, {kOrganizer, sim::cmd::ExecuteCoup{3}}},
        {kStart,
         sim::CommandSource::External,
         sim::Rejection::InvalidState,
         {kAlly, sim::cmd::ExecuteCoup{7}}},
    }};
    tools::CrisisSample sample;
    sample.observe_commands(orders);
    CHECK(sample.attempts == 1);
    CHECK(sample.success + sample.partial + sample.failed + sample.exposed == 0);
}

TEST_CASE("campaign statistics: count each coup and each exposure once across a wrapped outcome ring") {
    Fixture f;
    auto state = f.world.crisis();
    tools::CrisisSample sample;
    const auto push = [&](CoupOutcome outcome) {
        CoupLogEntry entry{};
        entry.seq = state.realm.next_log_seq++;
        entry.outcome = outcome;
        if (state.coup_log.size() == kCoupLogRing)
            state.coup_log.erase(state.coup_log.begin());
        state.coup_log.push_back(entry);
    };
    push(CoupOutcome::PlotExposed);
    push(CoupOutcome::Partial);
    REQUIRE(sample.observe(state, 0));
    REQUIRE(sample.observe(state, 1));
    for (std::size_t n = 0; n < kCoupLogRing; ++n)
        push(CoupOutcome::Failed);
    REQUIRE(sample.observe(state, 2));
    push(CoupOutcome::Success);
    REQUIRE(sample.observe(state, 3));
    CHECK(sample.exposed == 1);
    CHECK(sample.partial == 1);
    CHECK(sample.failed == kCoupLogRing);
    CHECK(sample.success == 1);

    tools::CrisisSample missed;
    CHECK_FALSE(missed.observe(state, 0));
    ++state.realm.next_log_seq;
    CHECK_FALSE(sample.observe(state, 4));
}

TEST_CASE("campaign statistics: only a new wedding of the observed house ends the wait") {
    using namespace test::crisis_plot;
    Fixture f;
    auto& world = f.world;
    pat::test::start_game(world, kPlayer);
    const auto wedding = [&](sim::DynastyId groom_house, sim::DynastyId bride_house) {
        sim::CharacterInit bride{};
        bride.dynasty = bride_house;
        bride.sex = sim::Sex::Female;
        bride.birth_date = kAdultBirth;
        sim::family::Marriage receipt{};
        receipt.groom = f.person(groom_house);
        receipt.bride = world.create_character(bride);
        receipt.groom_house = groom_house;
        receipt.bride_house = bride_house;
        receipt.wedding = world.today();
        REQUIRE(world.marry(receipt.groom, receipt.bride));
        REQUIRE(world.create_family_marriage(receipt).has_value());
    };
    wedding(kPlayer, kAlly);
    tools::HouseSample sample(world);
    REQUIRE(sample.observe(world));
    REQUIRE(sample.annual.size() == 1);
    CHECK(sample.annual.front().members == world.members_of(kPlayer).size());
    CHECK(sample.annual.front().honor == world.dynasties().honor[kPlayer.index()]);
    CHECK(sample.annual.front().treasury == world.treasury(sim::economy::AccountRef::of(kPlayer)));
    CHECK(sample.first_wedding == -1);
    (void)world.advance_day();
    wedding(kOrganizer, kAlly);
    REQUIRE(sample.observe(world));
    CHECK(sample.first_wedding == -1);
    (void)world.advance_day();
    wedding(kCrown, kPlayer);
    REQUIRE(sample.observe(world));
    CHECK(sample.first_wedding == 2);
    (void)world.advance_day();
    wedding(kPlayer, kAlly);
    REQUIRE(sample.observe(world));
    CHECK(sample.first_wedding == 2);
    CHECK(sample.annual.size() == 1);
}

TEST_CASE("campaign statistics: first extinction belongs to the selected house even between anniversaries") {
    using namespace test::crisis_plot;
    Fixture f;
    pat::test::start_game(f.world, kPlayer);
    tools::HouseSample sample(f.world);
    REQUIRE(sample.observe(f.world));
    CHECK(sample.extinct == -1);
    (void)f.world.advance_day();
    REQUIRE(f.world.die(f.head(kPlayer), sim::CauseOfDeath::Illness));
    REQUIRE(sample.observe(f.world));
    CHECK(sample.extinct == 1);
    const auto anniversary = sim::anniversary_in_year(kStart, kStart.year() + 1);
    while (f.world.today() < anniversary)
        (void)f.world.advance_day();
    REQUIRE(sample.observe(f.world));
    REQUIRE(sample.annual.size() == 2);
    CHECK(sample.annual.back().members == 0);
    CHECK(sample.annual.back().day == anniversary - kStart);
    CHECK(sample.extinct == 1);
}
