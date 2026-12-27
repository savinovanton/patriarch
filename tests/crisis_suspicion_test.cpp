#include "pat/sim/court/portfolio_pressure.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/suspicion.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;
constexpr auto kStart = Date::from_ymd(1703, 5, 1);
constexpr DynastyId kCrown{0}, kHouse{1};

struct SuspicionFixture {
    World world{kStart, 414};
    CrisisRules rules = CrisisRules::defaults();

    SuspicionFixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kHouse}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
            CharacterInit init;
            init.dynasty = house;
            init.sex = Sex::Male;
            init.birth_date = Date::from_ymd(1670, 1, 1);
            const auto head = world.create_character(init);
            REQUIRE(head.valid());
            REQUIRE(world.set_dynasty_head(house, head));
        }
        REQUIRE(world.enable_economy(kCrown));
        Realm realm;
        realm.enabled = 1;
        realm.emperor = world.dynasties().head[kCrown.index()];
        realm.line_house = realm.throne_house = kCrown;
        realm.reign_start = kStart - 365;
        realm.authority_x100 = 5000;
        REQUIRE(world.set_crisis_realm(realm));
    }
};

PortfolioRules pressure_rules() {
    PortfolioRules rules;
    rules.pressure_free = 0;
    rules.suspicion_per_pt_permille = 1000;
    rules.suspicion_month_cap = 100;
    PortfolioDef def;
    def.office = 8;
    def.weight = 10;
    def.courses.emplace_back();
    rules.portfolios.push_back(def);
    return rules;
}

std::int64_t term_value(const economy::Breakdown& details, std::uint16_t code) {
    const auto node = details.find(code);
    REQUIRE(node != economy::kNoNode);
    return details.node(node).value;
}

}  // namespace

TEST_CASE("crisis suspicion: saturation and hysteresis in both directions") {
    SuspicionFixture f;
    const auto& b = f.rules.balance;
    auto step = suspicion_after(f.world, kHouse, std::numeric_limits<std::int32_t>::max(), b);
    CHECK(step.row.value_x100 == kMaxPointsX100);
    CHECK(step.row.band == 3);
    CHECK(step.crossed == 1);
    CHECK(step.threshold == 3);
    step = suspicion_after(f.world, kHouse, std::numeric_limits<std::int32_t>::min(), b);
    CHECK(step.row.value_x100 == 0);
    CHECK(step.row.band == 0);

    const std::int32_t enter = (b.suspicion_band_low + b.suspicion_band_hysteresis) * 100;
    const std::int32_t leave = (b.suspicion_band_low - b.suspicion_band_hysteresis) * 100;
    step = suspicion_after(f.world, kHouse, enter - 1, b);
    CHECK(step.row.band == 0);
    step = suspicion_after(f.world, kHouse, enter, b);
    CHECK(step.row.band == 1);
    REQUIRE(f.world.set_crisis_suspicion(step.row));
    step = suspicion_after(f.world, kHouse, leave - enter, b);
    CHECK(step.row.band == 1);
    CHECK(step.crossed == 0);
    step = suspicion_after(f.world, kHouse, leave - enter - 1, b);
    CHECK(step.row.band == 0);
    CHECK(step.crossed == -1);
    CHECK(step.threshold == -1);
}

TEST_CASE("crisis suspicion: portfolio power and order heat expire") {
    SuspicionFixture f;
    const auto rules = pressure_rules();
    // Isolate portfolio power and order decay from the default five points of favour relief.
    REQUIRE(f.world.set_court_favor({.dynasty = kHouse, .favor_x100 = 0}));
    court::Portfolio seat;
    seat.type = 8;
    seat.controller = kHouse;
    seat.set_by = kHouse;
    seat.course_since = kStart;
    REQUIRE(f.world.set_court_portfolio(seat));
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 1000);
    seat.state = court::PortfolioState::Inertia;
    seat.next_step = kStart + 90;
    REQUIRE(f.world.set_court_portfolio(seat));
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 800);
    seat.state = court::PortfolioState::Rollback;
    REQUIRE(f.world.set_court_portfolio(seat));
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 0);

    court::PortfolioOrder order;
    order.type = 8;
    order.issuer = kHouse;
    order.holder = f.world.dynasties().head[kHouse.index()];
    order.date = kStart;
    order.noise_x100 = 180;
    order.execution_permille = 1000;
    REQUIRE(f.world.append_court_order(order));
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 180);
    for (int day = 0; day < 179; ++day)
        (void)f.world.advance_day();
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 1);
    (void)f.world.advance_day();
    CHECK(court::portfolio_pressure(f.world, kHouse, rules).suspicion_x100 == 0);
}

TEST_CASE("crisis suspicion: monthly terms include shortfalls and dangerous offices") {
    SuspicionFixture f;
    const auto court_rules = CourtRules::defaults();
    const PortfolioRules portfolios;
    REQUIRE(f.world.set_court_favor({.dynasty = kHouse, .favor_x100 = 6500}));
    REQUIRE(f.world
                .add_court_office({.type = 8,
                                   .holder = f.world.dynasties().head[kHouse.index()],
                                   .appointer = kCrown,
                                   .since = kStart,
                                   .patron = {}})
                .has_value());
    REQUIRE(f.world.set_crisis_suspicion({kHouse, 6000, 2, kStart}));
    auto realm = f.world.crisis().realm;
    realm.guard_control_x100 = 3900;
    REQUIRE(f.world.set_crisis_realm(realm));
    const auto due = kStart.first_of_next_month();
    REQUIRE(f.world.set_quota(kHouse, economy::QuotaKind::Money, 1, kStart, due).has_value());
    while (f.world.today() < due)
        (void)f.world.advance_day();
    (void)f.world.settle_quotas(0, due, true);
    REQUIRE(f.world.economy().outcomes.size() == 1);
    REQUIRE(f.world.economy().outcomes.seq.front() == 0);

    economy::Breakdown details;
    const auto hash = f.world.compute_hash();
    const auto delta = monthly_suspicion(f.world, kHouse, f.rules, &court_rules, portfolios, &details);
    CHECK(f.world.compute_hash() == hash);
    CHECK(delta == 505);
    CHECK(details.total() == delta);
    CHECK(details.is_consistent());
    CHECK(term_value(details, 16201) == 0);
    CHECK(term_value(details, 16202) == 10);
    CHECK(term_value(details, 16203) == 600);
    CHECK(term_value(details, 16204) == 150);
    CHECK(term_value(details, 16205) == -75);
    CHECK(term_value(details, 16206) == -180);
    CHECK(monthly_suspicion(f.world, kHouse, f.rules, &court_rules, portfolios) == delta);

    realm = f.world.crisis().realm;
    realm.guard_control_x100 = 4000;
    realm.last_calc = due;
    realm.quota_cursor = f.world.economy().outcomes.seq.front();
    REQUIRE(f.world.set_crisis_realm(realm));
    CHECK(monthly_suspicion(f.world, kHouse, f.rules, &court_rules, portfolios, &details) == -245);
    CHECK(term_value(details, 16203) == 0);
    CHECK(term_value(details, 16204) == 0);

    REQUIRE(f.world.set_crisis_suspicion({kHouse, 9999, 3, kStart}));
    realm.guard_control_x100 = 3900;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.rules.balance.suspicion_decay_pct = 0;
    f.rules.balance.suspicion_decay_min_x100 = 0;
    CHECK(monthly_suspicion(f.world, kHouse, f.rules, &court_rules, portfolios, &details) == 1);
    CHECK(details.is_consistent());
}