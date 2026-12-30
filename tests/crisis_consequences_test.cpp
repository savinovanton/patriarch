#include "pat/sim/crisis/coup_math.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/succession_disputes.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <variant>

#include "crisis_plot_fixture.hpp"
#include "game_goal_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::crisis_plot;
using namespace pat::sim;
using namespace pat::sim::crisis;

using Account = economy::AccountRef;

void prepare(Fixture& f) {
    auto realm = f.world.crisis().realm;
    realm.authority_x100 = 5000;
    REQUIRE(f.world.set_crisis_realm(realm));
    REQUIRE(f.world.set_initial_treasury(Account::of(kOrganizer), 100'000));
    REQUIRE(f.world.set_initial_treasury(Account::of(kAlly), 100'000));
}

void add_allies(Fixture& f, PlotId plot) {
    for (const auto ally : {f.head(kAlly), f.person(kAlly)}) {
        REQUIRE(f.world.add_crisis_plot_member({plot, ally, kAlly, PlotRole::Member, kStart, {}}));
    }
}

// Use actual plot creation, the stored calculation and the normal resolution boundary.
// The last defense term selects a regular failure, without changing production rules.
Command pending(Fixture& f, CoupOutcome wanted, bool hard = false) {
    prepare(f);
    const auto id = f.start();
    add_allies(f, id);
    auto active = *f.world.find_crisis_plot(id);
    active.state = PlotState::Executing;
    active.decision = f.world.today();
    active.readiness_x100 = kMaxPointsX100;
    REQUIRE(f.world.update_crisis_plot(active));
    std::array<std::int32_t, kCoupTerms> terms{};
    if (wanted == CoupOutcome::Failed && !hard)
        terms.back() = 2000;
    const auto odds = coup_from_terms(terms, *f.rules);
    std::uint16_t roll = 0;
    if (wanted == CoupOutcome::Partial)
        roll = odds.p_success;
    else if (wanted == CoupOutcome::Failed)
        roll = 999;
    const auto draw = roll_coup(odds, *f.rules, roll);
    REQUIRE(draw.outcome == wanted);
    REQUIRE((draw.severity == 2) == hard);
    return {
        {},
        cmd::ResolveCoup{id, draw.outcome, draw.severity, roll, odds.p_success, odds.p_partial, odds.terms}};
}

void resolve(Fixture& f, const Command& order) {
    const auto result = process_commands(f.world, {&order, 1}, CommandSource::Internal, f.log, f.content());
    REQUIRE(result.rejected == 0);
    REQUIRE(result.applied > 0);
}

void no_repeat(Fixture& f, const Command& order) {
    const auto before = f.world.compute_hash();
    const auto again = process_commands(f.world, {&order, 1}, CommandSource::Internal, f.log, f.content());
    CHECK(again.applied == 0);
    CHECK(again.rejected == 1);
    CHECK(f.world.compute_hash() == before);
}

void appoint_colonel(Fixture& f, CharacterId person) {
    constexpr court::OfficeTypeId colonel = 8;
    REQUIRE(f.world
                .add_court_office({.type = colonel,
                                   .locus = 0,
                                   .holder = person,
                                   .appointer = kCrown,
                                   .since = kStart,
                                   .patron = {}})
                .has_value());
}

}  // namespace

TEST_CASE("crisis consequences: accepted coups reset only the crown guard standing in the capital") {
    auto outcome = CoupOutcome::Success;
    SUBCASE("success") {}
    SUBCASE("partial success") {
        outcome = CoupOutcome::Partial;
    }
    SUBCASE("failure") {
        outcome = CoupOutcome::Failed;
    }
    Fixture f;
    const auto order = pending(f, outcome);
    for (std::uint32_t p = 0; p < 2; ++p) {
        REQUIRE(f.world.create_province(pat::core::StringId(100 + p),
                                        kCrown,
                                        pat::core::Fixed32::from_int(100)) == ProvinceId(p));
    }
    REQUIRE(f.world.enable_army(ProvinceId(0)));
    REQUIRE(f.world.set_initial_treasury(Account::crown(), 123'456));
    std::array<army::Army, 3> before;
    for (std::size_t i = 0; i < before.size(); ++i) {
        auto& row = before[i];
        row.owner_kind = army::OwnerKind::Crown;
        row.tag = i == 1 ? army::ArmyTag::Regular : army::ArmyTag::Guard;
        row.pos_kind = army::PosKind::InProvince;
        row.province = row.home = ProvinceId(i == 2 ? 1 : 0);
        row.comp = {1500, 200, 30, 0};
        row.morale_x100 = 8500;
        row.supply_x100 = 9000;
        row.quality = 55;
        row.pay_arrears_months = 1;
        row.commander = f.person(kCrown);
        row.raised_on = kStart;
        const auto id = f.world.create_army(row);
        REQUIRE(id.has_value());
        row.id = *id;
    }
    (void)f.world.advance_day();
    resolve(f, order);
    REQUIRE(f.world.army().armies.size() == before.size());
    for (std::size_t i = 0; i < before.size(); ++i) {
        auto expected = before[i];
        if (i == 0 && outcome != CoupOutcome::Failed) {
            expected.commander = {};
            expected.morale_x100 = 6000;
        }
        const auto* after = f.world.find_army(expected.id);
        REQUIRE(after != nullptr);
        CHECK(*after == expected);
        CHECK((after->flags & army::kArmyUnreliable) == 0);
    }
    if (outcome != CoupOutcome::Failed) {
        CHECK(f.world.treasury(Account::crown()) == 123'456);
    }
}

TEST_CASE("crisis consequences: a successful coup starts the player's six-month throne goal") {
    Fixture f;
    f.candidate = f.head(kOrganizer);
    REQUIRE(f.world.set_crisis_claim({f.candidate, kOrganizer, ClaimBasis::Blood, kStart}));
    pat::test::start_game(f.world, kOrganizer, game::Goal::Throne);
    const auto order = pending(f, CoupOutcome::Success);
    auto run = pat::test::campaign::campaign_simulation(f.world);
    run.set_crisis_content(f.rules);
    run.set_court_content(f.court_rules);
    run.restore_state(std::move(f.world), {order});
    const auto& tick = run.tick();
    REQUIRE(tick.internal_commands.rejected == 0);
    REQUIRE(tick.internal_commands.applied > 0);
    const auto& world = run.world();
    REQUIRE(world.crisis().realm.emperor == f.candidate);
    REQUIRE(world.crisis().realm.throne_house == kOrganizer);
    const auto accession = world.today();
    // Accession on May 21 qualifies at the first monthly review after November 21.
    run.run_days(Date::from_ymd(1703, 11, 30) - accession);
    const auto* goal = world.find_goal(game::kPrimarySlot);
    REQUIRE(goal != nullptr);
    CHECK(goal->hold_since == accession);
    CHECK(goal->state == game::GoalState::Active);
    CHECK(world.game().setup.status == game::GameStatus::Running);
    (void)run.tick();
    REQUIRE(world.today() == Date::from_ymd(1703, 12, 1));
    REQUIRE(world.find_goal(game::kPrimarySlot) != nullptr);
    CHECK(world.find_goal(game::kPrimarySlot)->state == game::GoalState::Done);
    CHECK(world.game().setup.status == game::GameStatus::Won);
    CHECK(world.game().setup.end_reason == game::EndReason::GoalReached);
    CHECK(world.game().setup.end_date == world.today());
}

TEST_CASE("crisis consequences: accession, loyalty and a single reward per participating house") {
    Fixture f;
    const auto predecessor = f.head(kCrown);
    const auto order = pending(f, CoupOutcome::Success);
    REQUIRE(f.world.set_crisis_stance({kPlayer, Stance::Loyalist, 3000, kStart, kStart}));
    const auto law = f.world.dynasties().succession_law[kCrown.index()];
    (void)f.world.advance_day();
    resolve(f, order);
    const auto& realm = f.world.crisis().realm;
    CHECK(realm.emperor == f.candidate);
    CHECK(realm.throne_house == kCrown);
    CHECK(realm.reign_start == f.world.today());
    CHECK(realm.authority_x100 == 4500);
    CHECK(realm.phase == 2);
    CHECK(realm.target_x100[kLegacySlot] == -800);
    CHECK(f.world.dynasties().succession_law[kCrown.index()] == law);
    CHECK(f.world.is_alive(predecessor));
    REQUIRE(f.world.court_disgrace(predecessor) != nullptr);
    CHECK(f.world.court_disgrace(predecessor)->until == f.world.today() + 365);
    CHECK(f.world.dynasties().honor[kCrown.index()] == -60);
    CHECK(f.world.dynasties().honor[kOrganizer.index()] == 20);
    CHECK(f.world.dynasties().honor[kAlly.index()] == 20);
    CHECK(f.world.crisis_suspicion_x100(kPlayer) == 2000);
    CHECK(f.world.crisis().claims.empty());
    CHECK(std::ranges::count_if(f.log.entries(), [](const LoggedCommand& entry) {
              const auto* receipt = std::get_if<cmd::TransferThrone>(&entry.command.payload);
              return receipt && receipt->reason == kCoupTransfer;
          }) == 1);
    no_repeat(f, order);
}

TEST_CASE("crisis consequences: partial success leaves the emperor but costs a concession") {
    Fixture f;
    const auto order = pending(f, CoupOutcome::Partial);
    appoint_colonel(f, f.head(kPlayer));
    (void)f.world.advance_day();
    resolve(f, order);
    const auto& realm = f.world.crisis().realm;
    CHECK(realm.emperor == f.head(kCrown));
    CHECK(realm.authority_x100 == 4000);
    CHECK(realm.target_x100[kLegacySlot] == -500);
    CHECK(realm.phase == 2);
    CHECK(f.world.court().offices.empty());
    CHECK(f.world.court_disgrace(f.head(kPlayer)) == nullptr);
    CHECK(f.world.dynasties().honor[kOrganizer.index()] == -10);
    CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 1500);
    CHECK(f.world.crisis_suspicion_x100(kAlly) == 1500);
    CHECK(f.world.treasury(Account::of(kAlly)) == 100'000);
    no_repeat(f, order);
}

TEST_CASE("crisis consequences: regular failure fines a house once for two members and spares the leader") {
    Fixture f;
    f.rules->balance.consequences_hard_execution_pm = 1000;
    const auto leader = f.head(kOrganizer);
    const auto order = pending(f, CoupOutcome::Failed);
    const auto rng = f.world.rng().save();
    (void)f.world.advance_day();
    resolve(f, order);
    CHECK(f.world.rng().save() == rng);
    CHECK(f.world.is_alive(leader));
    REQUIRE(f.world.court_disgrace(leader) != nullptr);
    CHECK(f.world.court_disgrace(leader)->until == f.world.today() + 730);
    CHECK(f.world.dynasties().honor[kOrganizer.index()] == -60);
    CHECK(f.world.dynasties().honor[kAlly.index()] == -30);
    CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 4000);
    CHECK(f.world.crisis_suspicion_x100(kAlly) == 2500);
    CHECK(f.world.treasury(Account::of(kOrganizer)) == 70'000);
    CHECK(f.world.treasury(Account::of(kAlly)) == 90'000);
    CHECK(f.world.treasury(Account::crown()) == 40'000);
    CHECK(f.world.crisis().realm.authority_x100 == 5500);
    CHECK(f.world.crisis().realm.target_x100[kLegacySlot] == -300);
    no_repeat(f, order);
}

TEST_CASE("crisis consequences: early exposure halves losses but keeps each suspicion increase intact") {
    Fixture f;
    prepare(f);
    const auto id = f.start();
    add_allies(f, id);
    const auto leader = f.head(kOrganizer);
    const Command order{{}, cmd::AdvancePlot{id, cmd::AdvancePlot::kDiscovered, 0, 0, 0, kPlotKnown}};
    resolve(f, order);
    CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 4000);
    CHECK(f.world.crisis_suspicion_x100(kAlly) == 2500);
    CHECK(f.world.dynasties().honor[kOrganizer.index()] == -30);
    CHECK(f.world.dynasties().honor[kAlly.index()] == -15);
    REQUIRE(f.world.court_disgrace(leader) != nullptr);
    CHECK(f.world.court_disgrace(leader)->until == f.world.today() + 365);
    CHECK(f.world.treasury(Account::of(kOrganizer)) == 85'000);
    CHECK(f.world.treasury(Account::of(kAlly)) == 95'000);
    CHECK(f.world.treasury(Account::crown()) == 20'000);
    CHECK(f.world.is_alive(leader));
    CHECK_FALSE(f.world.is_tonsured(f.candidate));
    CHECK(f.world.crisis().realm.authority_x100 == 5300);
    no_repeat(f, order);
}

TEST_CASE("crisis consequences: a saved hard failure issues one legal death and resolves the vacant head") {
    using namespace pat::sim::events;
    Fixture f;
    const auto leader = f.head(kOrganizer);
    const auto son = f.person(kOrganizer, Date::from_ymd(1684, 1, 1), leader);
    f.rules->balance.consequences_hard_execution_pm = 1000;
    const auto order = pending(f, CoupOutcome::Failed, true);
    auto live = f.simulation();
    install_succession_systems(live);
    const auto dispatcher =
        install_event_systems(live, std::make_shared<const EventSet>(), Catalog::engine());
    live.restore_state(f.world, {order});
    auto checkpoint = deserialize_save(serialize_save(live.world(), live.pending_internal()));
    REQUIRE(checkpoint.has_value());
    auto restored = f.simulation();
    install_succession_systems(restored);
    const auto replay_dispatcher =
        install_event_systems(restored, std::make_shared<const EventSet>(), Catalog::engine());
    restored.restore_state(std::move(checkpoint.value().world),
                           std::move(checkpoint.value().pending_internal));
    REQUIRE(live.tick().internal_commands.rejected == 0);
    REQUIRE(restored.tick().internal_commands.rejected == 0);
    const auto& world = live.world();
    CHECK(world.compute_hash() == restored.world().compute_hash());
    CHECK_FALSE(world.is_alive(leader));
    CHECK(world.is_alive(f.head(kAlly)));
    CHECK(world.dynasties().head[kOrganizer.index()] == son);
    CHECK(world.court_disgrace(leader) == nullptr);
    CHECK(world.treasury(Account::of(kOrganizer)) == 50'000);
    CHECK(world.treasury(Account::crown()) == 60'000);
    CHECK(world.crisis().realm.authority_x100 == 6000);
    CHECK(std::ranges::count_if(live.command_log().entries(), [&](const LoggedCommand& entry) {
              const auto* died = std::get_if<cmd::Die>(&entry.command.payload);
              return died && died->character == leader && died->cause == CauseOfDeath::Execution;
          }) == 1);
    CHECK(std::ranges::count_if(world.chronicle(kOrganizer), [&](const ChronicleEntry& row) {
              return row.kind == ChronicleKind::Death && row.a == leader &&
                     row.param == static_cast<std::int32_t>(CauseOfDeath::Execution);
          }) == 1);
    const auto death = [&](const Occurrence& event) {
        return event.action == action::kDeath &&
               event.param == static_cast<std::int32_t>(CauseOfDeath::Execution) &&
               event.roots[0] == Scope::make(ScopeKind::Character, leader.value()) &&
               event.roots[1] == Scope::make(ScopeKind::Dynasty, kOrganizer.value());
    };
    CHECK(std::ranges::count_if(dispatcher->occurrences(), death) == 1);
    CHECK(std::ranges::count_if(replay_dispatcher->occurrences(), death) == 1);
    (void)live.tick();
    CHECK(std::ranges::count_if(dispatcher->occurrences(), death) == 0);
    CHECK(live.world().crisis().coup_log.size() == 1);
    pat::test::require_valid(live.world());
}

TEST_CASE("crisis consequences: a disabled sanction or an underage leader consumes no execution draw") {
    Fixture f;
    f.rules->balance.consequences_hard_execution_pm = 1000;
    SUBCASE("disabled by the scenario") {
        f.rules->balance.consequences_execution_enabled = false;
    }
    SUBCASE("old enough to join the plot but still under eighteen") {
        const auto youth = f.person(kOrganizer, Date::from_ymd(1686, 1, 1));
        REQUIRE(f.world.set_dynasty_head(kOrganizer, youth));
    }
    const auto leader = f.head(kOrganizer);
    const auto order = pending(f, CoupOutcome::Failed, true);
    const auto rng = f.world.rng().save();
    (void)f.world.advance_day();
    resolve(f, order);
    CHECK(f.world.rng().save() == rng);
    CHECK(f.world.is_alive(leader));
    CHECK(f.world.treasury(Account::of(kOrganizer)) == 50'000);
    CHECK(f.world.treasury(Account::of(kAlly)) == 90'000);
    CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 4000);
    no_repeat(f, order);
}

TEST_CASE("crisis consequences: purges remove seats for a year and seize funds only on level three") {
    Fixture f;
    prepare(f);
    const auto holder = f.head(kOrganizer);
    appoint_colonel(f, holder);
    const auto award = f.court_rules->find_office(8)->honor_on_assign;
    REQUIRE(f.world.set_crisis_suspicion({kOrganizer, 3500, 1, kStart}));
    while (f.world.today().day() != 2)
        (void)f.world.advance_day();
    cmd::SetEmperorAgenda agenda;
    agenda.purge_target = kOrganizer;
    SUBCASE("an inquiry does not punish") {
        agenda.slots[2].level = 1;
    }
    SUBCASE("disgrace only") {
        agenda.slots[2].level = 2;
    }
    SUBCASE("disgrace and one tenth of the treasury") {
        agenda.slots[2].level = 3;
    }
    const Command order{{}, agenda};
    resolve(f, order);
    const auto level = agenda.slots[2].level;
    if (level == 1) {
        CHECK(f.world.court_disgrace(holder) == nullptr);
        CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 3500);
        CHECK(f.world.dynasties().honor[kOrganizer.index()] == 0);
    } else {
        CHECK(f.world.court_offices_of(holder).empty());
        REQUIRE(f.world.court_disgrace(holder) != nullptr);
        CHECK(f.world.court_disgrace(holder)->until == f.world.today() + 365);
        CHECK(f.world.crisis_suspicion_x100(kOrganizer) == 2500);
        CHECK(f.world.dynasties().honor[kOrganizer.index()] == -20 - award);
    }
    CHECK(f.world.treasury(Account::of(kOrganizer)) == (level == 3 ? 90'000 : 100'000));
    CHECK(f.world.treasury(Account::crown()) == (level == 3 ? 10'000 : 0));
    CHECK(f.world.is_alive(holder));
    no_repeat(f, order);
}
