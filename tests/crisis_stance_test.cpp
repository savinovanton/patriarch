#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/stance.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 5, 1);
constexpr auto kSince = Date::from_ymd(1703, 2, 1);
constexpr std::uint64_t kSeed = 414;
constexpr DynastyId kCrown{0}, kHouse{1}, kOther{2};
constexpr court::OfficeTypeId kColonel = 8;

struct Fixture {
    World world;
    CrisisRules rules = CrisisRules::defaults();
    CharacterId head;

    explicit Fixture(Date start = kStart) : world(start, kSeed) {
        REQUIRE(world.enable_dynasty_mode());
        for (auto house : {kCrown, kHouse, kOther}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
            REQUIRE(world.set_dynasty_head(house, person(house)));
        }
        head = world.dynasties().head[kHouse.index()];
        REQUIRE(world.enable_economy(kCrown));
        Realm realm;
        realm.enabled = 1;
        realm.emperor = world.dynasties().head[kCrown.index()];
        realm.line_house = realm.throne_house = kCrown;
        realm.reign_start = start - 365;
        realm.authority_x100 = 5000;
        REQUIRE(world.set_crisis_realm(realm));
    }

    CharacterId person(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.sex = Sex::Male;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    Simulation simulation() const {
        Simulation sim(world);
        install_monthly_system(
            sim,
            std::make_shared<const CrisisRules>(rules),
            std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults()),
            std::make_shared<const SuccessionRules>(SuccessionRules::defaults()));
        return sim;
    }
};

}  // namespace

TEST_CASE("crisis stance: hysteresis thresholds, claim or ambition gate, and three-month cooldown") {
    Fixture f;
    f.rules.balance.stance_decay_pm = 0;
    f.world.set_character_ambition(f.head, Fixed32::from_int(40));
    struct Transition {
        Stance before;
        std::int32_t loyalty;
        Stance after;
    };
    for (const auto& test : {Transition{Stance::Loyalist, 1000, Stance::Loyalist},
                             Transition{Stance::Loyalist, 999, Stance::Opportunist},
                             Transition{Stance::Opportunist, 1999, Stance::Opportunist},
                             Transition{Stance::Opportunist, 2000, Stance::Loyalist},
                             Transition{Stance::Opportunist, -3499, Stance::Opportunist},
                             Transition{Stance::Opportunist, -3500, Stance::Plotter},
                             Transition{Stance::Plotter, -2001, Stance::Plotter},
                             Transition{Stance::Plotter, -2000, Stance::Opportunist}}) {
        CAPTURE(test.before);
        CAPTURE(test.loyalty);
        REQUIRE(f.world.set_crisis_stance({kHouse, test.before, test.loyalty, kSince}));
        CHECK(calculate_stance(f.world, f.rules, kHouse) == cmd::SetStance{kHouse, test.after, test.loyalty});
    }

    f.world.set_character_ambition(f.head, Fixed32::from_int(39));
    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, -4000, kSince}));
    CHECK(calculate_stance(f.world, f.rules, kHouse) == cmd::SetStance{kHouse, Stance::Opportunist, -4000});
    REQUIRE(f.world.set_crisis_claim({f.head, kHouse, ClaimBasis::Blood, kStart}));
    CHECK(calculate_stance(f.world, f.rules, kHouse) == cmd::SetStance{kHouse, Stance::Plotter, -4000});

    f.rules.balance.stance_decay_pm = 20;
    const auto recent = Date::from_ymd(1703, 3, 1);
    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, -4000, recent}));
    CHECK(calculate_stance(f.world, f.rules, kHouse) == cmd::SetStance{kHouse, Stance::Opportunist, -3920});
}

TEST_CASE("crisis stance: loyalty terms add to the clamped forecast and quota shortfalls count once") {
    Fixture f(kStart - 1);
    const auto court_rules = CourtRules::defaults();
    REQUIRE(f.world.set_court_favor({.dynasty = kHouse, .favor_x100 = 6500}));
    REQUIRE(
        f.world
            .add_court_office(
                {.type = kColonel, .holder = f.head, .appointer = kCrown, .since = kStart - 1, .patron = {}})
            .has_value());
    REQUIRE(f.world.set_court_disgrace({f.person(kHouse), kStart + 10}));
    REQUIRE(f.world.set_crisis_suspicion({kHouse, 6000, 2, kStart - 1}));
    auto realm = f.world.crisis().realm;
    realm.authority_x100 = 8000;
    REQUIRE(f.world.set_crisis_realm(realm));
    for (const auto kind : {economy::QuotaKind::Money, economy::QuotaKind::Recruits}) {
        REQUIRE(f.world.set_quota(kHouse, kind, 1, kStart - 1, kStart).has_value());
    }
    (void)f.world.advance_day();
    (void)f.world.settle_quotas(0, kStart, true);

    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, -10000, kSince}));
    const auto hash = f.world.compute_hash();
    economy::Breakdown explanation;
    const auto forecast = calculate_stance(f.world, f.rules, kHouse, &court_rules, &explanation);
    CHECK(forecast == cmd::SetStance{kHouse, Stance::Opportunist, -10000});
    CHECK(forecast == calculate_stance(f.world, f.rules, kHouse, &court_rules));
    CHECK(f.world.compute_hash() == hash);
    REQUIRE_FALSE(explanation.empty());
    CHECK(explanation.root().code == 16510);
    CHECK(explanation.root().unit == economy::Unit::Points);
    CHECK(explanation.total() == Fixed32::from_int(-100).raw());
    CHECK(explanation.is_consistent());

    for (const auto& [code, half_points] : {std::pair{16511U, -196},
                                            std::pair{16512U, 3},
                                            std::pair{16513U, 3},
                                            std::pair{16514U, -16},
                                            std::pair{16515U, -8},
                                            std::pair{16516U, -10},
                                            std::pair{16518U, 3},
                                            std::pair{16519U, 21}}) {
        CAPTURE(code);
        const auto term = explanation.find(static_cast<std::uint16_t>(code));
        REQUIRE(term != economy::kNoNode);
        CHECK(explanation.node(term).value == Fixed32::from_ratio(half_points, 2).raw());
    }

    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, 2500, kSince}));
    CHECK(calculate_stance(f.world, f.rules, kHouse, &court_rules, &explanation) ==
          cmd::SetStance{kHouse, Stance::Opportunist, 1200});
    CHECK(explanation.total() == Fixed32::from_int(12).raw());
    // Reopening the monthly forecast must not charge the same two shortfalls again.
    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, 2500, kSince, kStart}));
    const auto reviewed = calculate_stance(f.world, f.rules, kHouse, &court_rules, &explanation);
    REQUIRE(reviewed.has_value());
    CHECK(reviewed->loyalty_x100 == 1600);
    CHECK(explanation.is_consistent());
}

TEST_CASE("crisis stance: command authorization and review dates") {
    Fixture f;
    using Assignment = cmd::SetStance;
    const CommandContent content{.crisis = &f.rules};
    const Command system{{}, Assignment{kHouse, Stance::Opportunist, 1450}};
    CHECK(static_cast<std::uint16_t>(type_of(system)) == 163);
    CHECK_FALSE(calculate_stance(f.world, f.rules, kHouse).has_value());
    CHECK(validate(f.world, system, content, CommandSource::Internal).has_value());

    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, 1500, kSince}));
    const auto external = validate(f.world, system, content);
    REQUIRE_FALSE(external.has_value());
    CHECK(external.error().reason == Rejection::NotAuthorized);
    const auto house = validate(f.world, {kHouse, system.payload}, content, CommandSource::Internal);
    REQUIRE_FALSE(house.has_value());
    CHECK(house.error().reason == Rejection::NotAuthorized);

    CommandLog rejected;
    for (const auto& invalid :
         {Assignment{kHouse, Stance::Rebel, 0}, Assignment{kHouse, Stance::Loyalist, 10001}}) {
        const Command order{{}, invalid};
        const auto verdict = validate(f.world, order, content, CommandSource::Internal);
        REQUIRE_FALSE(verdict.has_value());
        CHECK(verdict.error().reason == Rejection::InvalidArgument);
        rejected.append({kStart, CommandSource::Internal, verdict.error().reason, order});
    }
    const auto decoded = CommandLog::deserialize(rejected.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == rejected);

    const World disabled{kStart, kSeed};
    CHECK_FALSE(calculate_stance(disabled, f.rules, kHouse).has_value());
    CHECK_FALSE(validate(disabled, system, content, CommandSource::Internal).has_value());

    REQUIRE(validate(f.world, system, content, CommandSource::Internal).has_value());
    apply(f.world, system, content);
    REQUIRE(f.world.find_crisis_stance(kHouse) != nullptr);
    CHECK(*f.world.find_crisis_stance(kHouse) ==
          StanceRow{kHouse, Stance::Opportunist, 1450, kSince, kStart});

    const Command change{{}, Assignment{kHouse, Stance::Loyalist, 2000}};
    REQUIRE(validate(f.world, change, content, CommandSource::Internal).has_value());
    apply(f.world, change, content);
    CHECK(*f.world.find_crisis_stance(kHouse) == StanceRow{kHouse, Stance::Loyalist, 2000, kStart, kStart});

    REQUIRE(f.world.die(f.head, CauseOfDeath::Illness));
    CHECK_FALSE(calculate_stance(f.world, f.rules, kHouse).has_value());
}

TEST_CASE("crisis stance: monthly slots enqueue one review per tracked house and replay it") {
    Fixture f;
    REQUIRE(f.world.set_crisis_stance({kHouse, Stance::Opportunist, 2500, kSince}));
    REQUIRE(f.world.set_crisis_stance({kOther, Stance::Opportunist, -4000, kSince}));
    auto sim = f.simulation();
    ReplayRecorder recorder(kSeed, 414, kStart, 7);
    for (int day = 2; day <= 31; ++day) {
        (void)sim.tick();
        recorder.after_tick(sim);
    }

    const auto* house = sim.world().find_crisis_stance(kHouse);
    const auto* other = sim.world().find_crisis_stance(kOther);
    REQUIRE(house != nullptr);
    REQUIRE(other != nullptr);
    CHECK(*house == StanceRow{kHouse, Stance::Loyalist, 2450, kStart + 2, kStart + 2});
    CHECK(*other == StanceRow{kOther, Stance::Opportunist, -3920, kSince, kStart + 3});
    CHECK(sim.world().find_crisis_stance(kCrown) == nullptr);
    CHECK(std::ranges::count_if(sim.command_log().entries(), [](const auto& entry) {
              return entry.accepted() && entry.source == CommandSource::Internal &&
                     std::holds_alternative<cmd::SetStance>(entry.command.payload);
          }) == 2);

    const auto log = CommandLog::deserialize(sim.command_log().serialize());
    REQUIRE(log.has_value());
    CHECK(log.value() == sim.command_log());

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(replay.has_value());
    auto playback = f.simulation();
    CHECK(play_replay(playback, replay.value()).ok);
    CHECK(playback.world().compute_hash() == sim.world().compute_hash());
    CHECK(playback.command_log() == sim.command_log());
}
