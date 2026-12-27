#include <doctest/doctest.h>

#include "../tools/simcli/campaign_statistics.hpp"
#include "crisis_plot_fixture.hpp"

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
