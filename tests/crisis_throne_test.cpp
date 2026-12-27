#include "pat/sim/calendar.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/invariants.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "crisis_checkpoint.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::crisis;

constexpr Date kStart = Date::from_ymd(1703, 5, 20);
constexpr std::uint64_t kSeed = 17;
constexpr DynastyId kCrown{0};
constexpr DynastyId kRival{1};
constexpr DynastyId kOther{2};
constexpr DynastyId kThird{3};

struct Fixture {
    World world;
    CrisisRules rules = CrisisRules::defaults();
    CharacterId emperor;

    explicit Fixture(Date start = kStart) : world(start, kSeed) {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kRival, kOther, kThird}) {
            REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1U)) == house);
        }
        emperor = person(kCrown, 57);
        Realm realm;
        realm.enabled = 1;
        realm.throne_house = kCrown;
        realm.line_house = kCrown;
        realm.emperor = emperor;
        realm.reign_start = start - 100;
        realm.stability_x100 = 6000;
        realm.authority_x100 = 6000;
        realm.guard_control_x100 = 6000;
        REQUIRE(world.set_crisis_realm(realm));
    }

    CharacterId person(DynastyId house, int age, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(world.today().year() - age, 1, 1);
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    [[nodiscard]] Simulation simulation() const {
        Simulation sim(world);
        install_throne_system(sim, std::make_shared<const CrisisRules>(rules));
        return sim;
    }

    [[nodiscard]] Command death() const { return {{}, cmd::Die{emperor, CauseOfDeath::Illness}}; }

    void require_valid(const World& result) const {
        pat::test::require_valid(result);
        const auto problems = check_crisis_invariants(result, rules);
        for (const auto& problem : problems) {
            MESSAGE(problem);
        }
        REQUIRE(problems.empty());
    }
};

void tick(Simulation& sim, ReplayRecorder* recorder = nullptr) {
    (void)sim.tick();
    if (recorder != nullptr) {
        recorder->after_tick(sim);
    }
}

void require_transfer(const Simulation& sim, CharacterId to, std::uint8_t reason) {
    const auto entries = sim.command_log().entries();
    const auto transfer = [&](const LoggedCommand& entry) {
        const auto* command = std::get_if<cmd::TransferThrone>(&entry.command.payload);
        return command != nullptr && entry.accepted() && command->reason == reason;
    };
    REQUIRE(std::ranges::count_if(entries, transfer) == 1);
    const auto entry = std::ranges::find_if(entries, transfer);
    CHECK(entry->source == CommandSource::Internal);
    CHECK(entry->date == sim.world().today());
    CHECK(std::get<cmd::TransferThrone>(entry->command.payload).to == to);
}

Date require_vacancy(const Simulation& sim, InterregnumReason reason) {
    const auto& realm = sim.world().crisis().realm;
    REQUIRE_FALSE(realm.emperor.valid());
    REQUIRE(realm.interregnum_since == sim.world().today());
    REQUIRE(realm.interregnum_until == realm.interregnum_since + 90);
    CHECK(realm.interregnum_reason == reason);
    CHECK(realm.phase == kCoupWindowPhase);
    require_transfer(sim, {}, 5);
    return realm.interregnum_until;
}

void finish_vacancy(Simulation& sim, Date deadline, CharacterId winner, ReplayRecorder* recorder = nullptr) {
    while (sim.world().today() < deadline - 1) {
        tick(sim, recorder);
        REQUIRE_FALSE(sim.world().crisis().realm.emperor.valid());
    }
    REQUIRE(sim.world().today() == deadline - 1);
    tick(sim, recorder);
    const auto& realm = sim.world().crisis().realm;
    CHECK(realm.emperor == winner);
    CHECK(realm.reign_start == deadline);
    CHECK(realm.phase == 2);
    CHECK(realm.phase_since == deadline);
    CHECK(realm.max_phase == kCoupWindowPhase);
    CHECK(realm.interregnum_since == kNoDate);
    CHECK(realm.interregnum_until == kNoDate);
    CHECK(realm.target_x100[kLegacySlot] == -1000);
    CHECK(sim.world().crisis().claims.empty());
    CHECK(sim.world().crisis().support.empty());
    require_transfer(sim, winner, 2);
}

}  // namespace

TEST_CASE("throne runtime: only the next internal command boundary may seat the lawful heir") {
    Fixture f;
    f.rules.balance.phases_after_throne = 1;
    const auto heir = f.person(kCrown, 27, f.emperor);
    const auto head = f.person(kCrown, 34);
    REQUIRE(f.world.set_dynasty_head(kCrown, head));
    Simulation sim = f.simulation();

    // A forged system actor submits the same transfer a trusted system will emit after the death.
    REQUIRE(sim.submit(f.death()));
    REQUIRE(sim.submit({{}, cmd::TransferThrone{heir, 1}}));
    const auto& death = sim.tick();
    const auto death_date = death.date;
    REQUIRE(death.external_commands.applied == 1);
    REQUIRE(death.external_commands.rejected == 1);
    CHECK(sim.command_log().entries().back().outcome == Rejection::NotAuthorized);
    CHECK(sim.world().is_archived(f.emperor));
    CHECK(sim.world().crisis().realm.emperor == f.emperor);
    CHECK_FALSE(RealmEmperorSource{}.current(sim.world()).valid());
    f.require_valid(sim.world());

    tick(sim);
    CHECK(sim.world().crisis().realm.emperor == heir);
    CHECK(sim.world().crisis().realm.reign_start == death_date + 1);
    CHECK(sim.world().crisis().realm.phase == 1);
    CHECK(sim.world().crisis().realm.phase_since == death_date + 1);
    CHECK(sim.world().crisis().realm.max_phase == 1);
    CHECK(sim.world().crisis().realm.interregnum_since == kNoDate);
    CHECK(sim.world().dynasties().head[kCrown.index()] == head);
    require_transfer(sim, heir, 1);
    f.require_valid(sim.world());
}

TEST_CASE("throne runtime: a death earlier in the batch invalidates the proposed heir on the same day") {
    Fixture f;
    const auto first = f.person(kCrown, 29, f.emperor);
    CharacterId second;
    SUBCASE("the next living child succeeds") {
        second = f.person(kCrown, 24, f.emperor);
    }
    SUBCASE("no surviving child opens the vacancy") {}
    Simulation sim = f.simulation();
    REQUIRE(sim.submit(f.death()));
    tick(sim);
    const auto due = sim.world().today() + 1;
    const auto queued = sim.pending_internal();
    REQUIRE(std::ranges::any_of(queued, [first](const Command& cmd) {
        const auto* proposal = std::get_if<pat::sim::cmd::TransferThrone>(&cmd.payload);
        return proposal && proposal->to == first;
    }));
    std::vector<Command> batch{{{}, cmd::Die{first, CauseOfDeath::Illness}}};
    batch.insert(batch.end(), queued.begin(), queued.end());
    sim.restore_state(sim.world(), std::move(batch));
    tick(sim);
    CHECK(sim.world().today() == due);
    CHECK_FALSE(sim.world().is_alive(first));
    if (second.valid()) {
        CHECK(sim.world().crisis().realm.emperor == second);
        require_transfer(sim, second, 1);
    } else {
        (void)require_vacancy(sim, InterregnumReason::NoHeir);
    }
    f.require_valid(sim.world());
}

TEST_CASE(
    "throne runtime: ninety-day interregnum presses the first three E8 claims and breaks a tie by rank") {
    Fixture f;
    // Create the eldest last, so a lower ID cannot accidentally win the rank tie.
    const auto fourth = f.person(kCrown, 20, f.emperor);
    const auto third = f.person(kCrown, 23, f.emperor);
    const auto second = f.person(kCrown, 26, f.emperor);
    const auto eldest = f.person(kCrown, 30, f.emperor);
    family::SuccessionState appointment;
    appointment.dynasty = kCrown;
    appointment.designated_heir = second;
    REQUIRE(f.world.set_family_succession(appointment));
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 2900;
    REQUIRE(f.world.set_crisis_realm(realm));
    f.rules.claims.legal = {0, 0, 0};
    f.rules.claims.basis_designation_other = 0;
    Simulation sim = f.simulation();

    REQUIRE(sim.submit(f.death()));
    tick(sim);
    CHECK(sim.world().crisis().realm.emperor == f.emperor);
    tick(sim);
    const auto deadline = require_vacancy(sim, InterregnumReason::LowStability);
    f.require_valid(sim.world());
    tick(sim);
    REQUIRE(sim.world().crisis().claims.size() == 3);
    for (const auto candidate : {eldest, second, third}) {
        const auto* claim = sim.world().find_crisis_claim(candidate);
        REQUIRE(claim != nullptr);
        CHECK(claim->flags == kClaimBySystem);
        CHECK(claim->basis == (candidate == second ? ClaimBasis::Appointed : ClaimBasis::Blood));
    }
    CHECK(sim.world().find_crisis_claim(fourth) == nullptr);
    finish_vacancy(sim, deadline, eldest);
    f.require_valid(sim.world());
}

TEST_CASE("throne runtime: a close challenge opens an interregnum and support can overturn E8 rank") {
    Fixture f;
    const auto heir = f.person(kCrown, 28, f.emperor);
    const auto challenger = f.person(kCrown, 24, f.emperor);
    const auto councilor = f.person(kOther, 43);
    const auto opponent = f.person(kThird, 42);
    REQUIRE(f.world.set_dynasty_head(kThird, opponent));
    REQUIRE(f.world.set_dynasty_head(kOther, councilor));
    court::Office seat;
    seat.type = 12;  // duma_boyar
    seat.holder = councilor;
    seat.since = kStart;
    REQUIRE(f.world.add_court_office(seat));
    auto realm = f.world.crisis().realm;
    realm.phase = 1;
    realm.max_phase = 1;
    realm.phase_since = kStart;
    REQUIRE(f.world.set_crisis_realm(realm));
    Simulation sim = f.simulation();

    sim.set_court_content(std::make_shared<const CourtRules>(CourtRules::defaults()));
    REQUIRE(sim.submit({kCrown, cmd::PressClaim{challenger, ClaimBasis::Blood}}));
    CHECK(sim.tick().external_commands.applied == 1);
    REQUIRE(sim.world().find_crisis_claim(challenger) != nullptr);
    REQUIRE(sim.world().find_crisis_claim(heir) == nullptr);
    const auto economy = pat::sim::economy::EconomyRules::defaults();
    const auto succession = SuccessionRules::defaults();
    CHECK(collect_realm_aggregates(sim.world(), f.rules, economy, succession).politics.rival_claims == 1);
    auto stricter = f.rules;
    stricter.balance.components_clarity_rival_margin = 100;
    CHECK(collect_realm_aggregates(sim.world(), stricter, economy, succession).politics.rival_claims == 0);
    REQUIRE(sim.submit(f.death()));
    tick(sim);
    tick(sim);
    const auto deadline = require_vacancy(sim, InterregnumReason::Contested);

    REQUIRE(sim.submit({kOther, cmd::SupportClaim{challenger, 1}}));
    CHECK(sim.tick().external_commands.applied == 1);
    const auto* support = sim.world().find_crisis_claim_support(kOther);
    REQUIRE(support != nullptr);
    CHECK(support->claimant == challenger);
    REQUIRE(sim.submit({kThird, cmd::SupportClaim{heir, 1}}));
    CHECK(sim.tick().external_commands.applied == 1);
    const auto before = sim.world().court_favor_x100(kOther);
    finish_vacancy(sim, deadline, challenger);
    CHECK(sim.world().court_favor_x100(kOther) == before + 1'000);
    CHECK(sim.world().get_opinion(opponent, challenger) == pat::core::Fixed32::from_int(-10));
    f.require_valid(sim.world());
}

TEST_CASE("throne runtime: an opportunist AI house backs the leading claimant on its monthly review") {
    const auto start = Date::from_ymd(1703, 5, 28);
    Fixture f(start);
    // Give the weaker claimant the lower ID so iteration order alone cannot select the leader.
    const auto challenger = f.person(kCrown, 24, f.emperor);
    const auto heir = f.person(kCrown, 28, f.emperor);
    for (const auto house : {kOther, kThird}) {
        REQUIRE(f.world.set_dynasty_head(house, f.person(house, 40)));
        REQUIRE(f.world.set_crisis_stance({house, Stance::Opportunist, 0, start}));
    }
    game::Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = start;
    setup.player = kThird;
    REQUIRE(f.world.create_game(setup, game::Goal::Survive));
    REQUIRE(f.world.enable_economy(kCrown));
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 2900;
    REQUIRE(f.world.set_crisis_realm(realm));
    Simulation sim = f.simulation();
    install_monthly_system(sim,
                           std::make_shared<const CrisisRules>(f.rules),
                           std::make_shared<const economy::EconomyRules>(economy::EconomyRules::defaults()),
                           std::make_shared<const SuccessionRules>(SuccessionRules::defaults()));

    REQUIRE(sim.submit(f.death()));
    tick(sim);
    tick(sim);
    (void)require_vacancy(sim, InterregnumReason::LowStability);
    for (const auto house : {kOther, kThird}) {
        REQUIRE(sim.submit({house, cmd::SupportClaim{challenger, 1}}));
    }
    REQUIRE(sim.tick().external_commands.applied == 2);
    REQUIRE(sim.world().find_crisis_claim(challenger) != nullptr);
    REQUIRE(sim.world().find_crisis_claim(heir) != nullptr);

    const auto review = Date::from_ymd(1703, 6, 3);
    REQUIRE(is_monthly_slot(kOther.value(), review));
    REQUIRE(is_monthly_slot(kThird.value(), review + 1));
    while (sim.world().today() < review) {
        tick(sim);
    }
    const auto predecessor = throne_predecessor(sim.world());
    const auto content = sim.installed_rules();
    REQUIRE(claim_strength(sim.world(), heir, predecessor, content).strength_x100 >
            claim_strength(sim.world(), challenger, predecessor, content).strength_x100);
    const auto* support = sim.world().find_crisis_claim_support(kOther);
    REQUIRE(support != nullptr);
    CHECK(support->claimant == challenger);

    tick(sim);
    support = sim.world().find_crisis_claim_support(kOther);
    REQUIRE(support != nullptr);
    CHECK(*support == ClaimSupport{kOther, heir, review + 1});
    const auto entries = sim.command_log().entries();
    const auto switched = std::ranges::find_if(entries, [heir](const LoggedCommand& entry) {
        const auto* command = std::get_if<cmd::SupportClaim>(&entry.command.payload);
        return command != nullptr && command->claimant == heir && command->support == 1 &&
               entry.command.actor == kOther && entry.source == CommandSource::Internal && entry.accepted();
    });
    REQUIRE(switched != entries.end());
    CHECK(switched->date == review + 1);

    tick(sim);
    const auto* player_support = sim.world().find_crisis_claim_support(kThird);
    REQUIRE(player_support != nullptr);
    CHECK(player_support->claimant == challenger);
    CHECK_FALSE(sim.world().crisis().realm.emperor.valid());
    f.require_valid(sim.world());
}

TEST_CASE("throne runtime: equal unranked claims resolve by ID and replay exactly") {
    Fixture f;
    const auto winner = f.person(kRival, 23, f.emperor);
    const auto loser = f.person(kRival, 29, f.emperor);
    // THR-A1: losing the sovereign without an heir opens the window even above 35 points.
    // The deceased held the crown for a different house than the legitimate line.
    auto realm = f.world.crisis().realm;
    realm.stability_x100 = 4500;
    realm.band = 1;
    realm.line_house = kRival;
    REQUIRE(f.world.set_crisis_realm(realm));
    pat::test::start_game(f.world, kRival);
    Simulation sim = f.simulation();
    ReplayRecorder recorder(kSeed, 409, kStart, 1);

    REQUIRE(sim.submit(f.death()));
    tick(sim, &recorder);
    tick(sim, &recorder);
    const auto deadline = require_vacancy(sim, InterregnumReason::NoHeir);

    CHECK(events::autopause_pending(sim.world()));

    // Press the higher ID first, so insertion order cannot decide the tie.
    REQUIRE(sim.submit({kRival, cmd::PressClaim{loser, ClaimBasis::Blood}}));
    REQUIRE(sim.submit({kRival, cmd::PressClaim{winner, ClaimBasis::Blood}}));
    tick(sim, &recorder);
    REQUIRE(sim.world().find_crisis_claim(winner) != nullptr);
    REQUIRE(sim.world().find_crisis_claim(loser) != nullptr);
    while (sim.world().today() < deadline - 45)
        tick(sim, &recorder);
    auto restored = f.simulation();
    pat::test::restore_crisis_checkpoint(sim, restored);
    finish_vacancy(sim, deadline, winner, &recorder);
    finish_vacancy(restored, deadline, winner);
    CHECK(restored.world().compute_hash() == sim.world().compute_hash());
    CHECK(std::ranges::equal(restored.pending_internal(), sim.pending_internal()));
    CHECK(sim.world().crisis().realm.throne_house == kRival);
    f.require_valid(sim.world());

    const auto replay = deserialize_replay(serialize_replay(recorder.finish(sim)));
    REQUIRE(replay.has_value());
    CHECK(replay.value().commands.size() == 3);
    Simulation playback = f.simulation();
    CHECK(play_replay(playback, replay.value()).ok);
    CHECK(playback.world().compute_hash() == sim.world().compute_hash());
    CHECK(playback.command_log() == sim.command_log());
    f.require_valid(playback.world());
}

TEST_CASE("throne runtime: without any claims the most honored adult house head takes the throne") {
    Fixture f;
    const auto less_honored = f.person(kRival, 33);
    const auto winner = f.person(kOther, 38);
    const auto child = f.person(kThird, 8);
    REQUIRE(f.world.set_dynasty_head(kRival, less_honored));
    REQUIRE(f.world.set_dynasty_head(kOther, winner));
    REQUIRE(f.world.set_dynasty_head(kThird, child));
    f.world.add_honor(kRival, 100);
    f.world.add_honor(kOther, 300);
    f.world.add_honor(kThird, 1000);
    Simulation sim = f.simulation();

    REQUIRE(sim.submit(f.death()));
    tick(sim);
    tick(sim);
    const auto deadline = require_vacancy(sim, InterregnumReason::NoHeir);
    tick(sim);
    REQUIRE(sim.world().crisis().claims.empty());
    finish_vacancy(sim, deadline, winner);
    CHECK(sim.world().crisis().realm.throne_house == kOther);
    CHECK(sim.world().crisis().realm.line_house == kCrown);
    f.require_valid(sim.world());
}
