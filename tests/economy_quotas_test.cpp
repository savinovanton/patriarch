#include "pat/sim/command.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/economy/recruits.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "economy_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::economy;
using pat::core::Fixed32;
using pat::core::StringId;
using pat::test::default_rules;
using pat::test::economy_sim;
using pat::test::require_valid;

namespace {

constexpr DynastyId kPayer(0);
constexpr AccountRef kPayerAccount = AccountRef::of(kPayer);
constexpr Date kJanuary = Date::from_ymd(1703, 1, 1);
constexpr Date kFebruary = Date::from_ymd(1703, 2, 1);
constexpr Date kMarch = Date::from_ymd(1703, 3, 1);

World make_world() {
    World world(kJanuary - 1, 12);
    (void)world.create_dynasty(StringId(1));
    (void)world.create_dynasty(StringId(2));
    REQUIRE(world.enable_economy());
    return world;
}

Command quota(QuotaKind kind,
              std::int64_t amount,
              Date period_start = kJanuary,
              Date deadline = kFebruary,
              DynastyId dynasty = kPayer,
              DynastyId actor = {}) {
    return {actor, cmd::SetQuota{dynasty, kind, amount, period_start, deadline}};
}

Rejection rejection(const World& world, const Command& command) {
    const auto verdict = validate(world, command);
    return verdict.has_value() ? Rejection::None : verdict.error().reason;
}

void impose(World& world, const Command& command) {
    REQUIRE(validate(world, command).has_value());
    apply(world, command);
}

Kopecks last_closed_line(const World& world, AccountRef account, LedgerCode code) {
    const auto row = world.resolve_account(account);
    const auto line = ledger_index(code);
    REQUIRE(row.has_value());
    REQUIRE(line.has_value());
    return world.economy().accounts.ring_lines(*row, 0)[*line];
}

}  // namespace

TEST_CASE("imperial quotas: SetQuota has tag 40 and requires a system actor and valid terms") {
    World world = make_world();
    const auto money = quota(QuotaKind::Money, 42);
    CHECK(static_cast<std::uint16_t>(type_of(money)) == 40);
    CHECK(to_string(type_of(money)) == "SetQuota");
    const auto before = world.compute_hash();
    CHECK(rejection(world, quota(QuotaKind::Money, 42, kJanuary, kFebruary, kPayer, kPayer)) ==
          Rejection::NotAuthorized);
    CHECK(rejection(world, quota(QuotaKind::Money, 42, kJanuary, kFebruary, DynastyId(2))) ==
          Rejection::UnknownEntity);
    CHECK(rejection(world, quota(QuotaKind::Money, 0)) == Rejection::InvalidArgument);
    CHECK(rejection(world, quota(static_cast<QuotaKind>(2), 42)) == Rejection::InvalidArgument);
    CHECK(rejection(world, quota(QuotaKind::Money, 42, kFebruary, kJanuary)) == Rejection::InvalidArgument);
    CHECK(rejection(world, quota(QuotaKind::Money, 42, kJanuary, kFebruary + 1)) ==
          Rejection::InvalidArgument);
    CHECK(rejection(world, quota(QuotaKind::Money, 42, kJanuary, Date::from_days(kSaneDateLimit + 1))) ==
          Rejection::InvalidArgument);
    CHECK(rejection(World(kJanuary, 12), money) == Rejection::InvalidState);
    CHECK(world.compute_hash() == before);

    impose(world, money);
    CHECK(world.economy().quotas.quota_id == std::vector<std::uint32_t>{0});
    CHECK(world.economy().meta.next_quota_id == 1);
    CHECK(world.compute_hash() != before);
    require_valid(world);
}

TEST_CASE("imperial quotas: consecutive deadlines post actual money and recruits once") {
    EconomyRules rules = default_rules();
    rules.recruit.quota_penalty_honor = 7;
    World world = make_world();
    REQUIRE(world.set_initial_treasury(kPayerAccount, 100));
    world.economy_columns_mut().manpower_reserve[kPayer.index()] = 3;
    Simulation simulation = economy_sim(std::move(world), rules);
    REQUIRE(simulation.submit(quota(QuotaKind::Recruits, 8, kFebruary, kMarch)));
    REQUIRE(simulation.submit(quota(QuotaKind::Money, 75)));
    REQUIRE(simulation.submit(quota(QuotaKind::Money, 40, kFebruary, kMarch)));

    simulation.run_days(kFebruary - kJanuary);
    const auto& state = simulation.world().economy();
    CHECK(state.outcomes.size() == 0);
    CHECK(state.quotas.size() == 3);
    CHECK(state.incidents.size() == 0);
    (void)simulation.tick();
    CHECK(simulation.world().today() == kFebruary);
    CHECK(last_closed_line(simulation.world(), kPayerAccount, LedgerCode::QuotaMoney) == -75);
    CHECK(last_closed_line(simulation.world(), AccountRef::crown(), LedgerCode::QuotaCollected) == 75);
    CHECK(state.quotas.quota_id == std::vector<std::uint32_t>{0, 2});
    CHECK(state.outcomes.delivered == std::vector<std::int64_t>{75});
    CHECK(state.outcomes.flags == std::vector<std::uint8_t>{0});
    CHECK(simulation.world().dynasties().honor[kPayer.index()] == 0);
    CHECK(state.dynasties.manpower_reserve[kPayer.index()] == 3);

    simulation.run_days(kMarch - kFebruary);
    CHECK(simulation.world().today() == kMarch);
    CHECK(state.quotas.size() == 0);
    CHECK(state.dynasties.manpower_reserve[kPayer.index()] == 0);
    CHECK(simulation.world().treasury(kPayerAccount) == 0);
    CHECK(simulation.world().treasury(AccountRef::crown()) == 100);
    CHECK(last_closed_line(simulation.world(), kPayerAccount, LedgerCode::QuotaMoney) == -25);
    CHECK(last_closed_line(simulation.world(), AccountRef::crown(), LedgerCode::QuotaCollected) == 25);
    CHECK(state.outcomes.seq == std::vector<std::uint32_t>{0, 1, 2});
    CHECK(state.outcomes.due == std::vector<std::int64_t>{75, 8, 40});
    CHECK(state.outcomes.delivered == std::vector<std::int64_t>{75, 3, 25});
    CHECK(state.outcomes.settled_on == std::vector<Date>{kFebruary, kMarch, kMarch});
    constexpr std::uint8_t short_with_penalty = kQuotaOutcomeShort | kQuotaOutcomePenalty;
    CHECK(state.outcomes.flags == std::vector<std::uint8_t>{0, short_with_penalty, short_with_penalty});
    CHECK(simulation.world().dynasties().honor[kPayer.index()] == -14);
    constexpr auto short_kind = static_cast<std::uint8_t>(IncidentKind::QuotaShort);
    CHECK(state.incidents.kind == std::vector<std::uint8_t>{short_kind, short_kind});
    CHECK(state.incidents.dynasty == std::vector<DynastyId>{kPayer, kPayer});
    CHECK(state.incidents.param == std::vector<std::int32_t>{5, 15});
    CHECK(state.incidents.date == std::vector<Date>{kMarch, kMarch});

    simulation.run_days(kMarch.first_of_next_month() - kMarch);
    CHECK(state.outcomes.seq == std::vector<std::uint32_t>{0, 1, 2});
    CHECK(state.incidents.size() == 2);
    require_valid(simulation.world(), rules);
}

TEST_CASE("imperial quotas: the paired books respect transfer bounds") {
    World world = make_world();
    constexpr Kopecks amount = kMaxPostingKop + 50;
    Kopecks expected = amount;
    SUBCASE("a fully paid quota can use more than one posting") {}
    SUBCASE("the crown balance limits a transfer") {
        expected = 20;
        REQUIRE(world.set_initial_treasury(AccountRef::crown(), kMaxTreasuryKop - expected));
    }
    SUBCASE("a dynasty in debt delivers nothing and does not go deeper into debt") {
        expected = 0;
    }
    const Kopecks opening = expected == 0 ? -1 : amount;
    REQUIRE(world.set_initial_treasury(kPayerAccount, opening));
    impose(world, quota(QuotaKind::Money, amount));
    while (world.today() < kFebruary) {
        (void)world.advance_day();
    }
    const auto report = settle_month(world, default_rules(), {}, kFebruary);
    CHECK(report.closed);
    CHECK(report.refused_kop == (opening > 0 ? amount - expected : 0));
    CHECK(world.economy().outcomes.delivered == std::vector<std::int64_t>{expected});
    CHECK(world.treasury(kPayerAccount) == opening - expected);
    CHECK(last_closed_line(world, kPayerAccount, LedgerCode::QuotaMoney) == -expected);
    CHECK(last_closed_line(world, AccountRef::crown(), LedgerCode::QuotaCollected) == expected);
    require_valid(world);
}

TEST_CASE("imperial quotas: active recruit quotas reduce a dynasty's potential once across its provinces") {
    World world = make_world();
    const auto other = world.create_province(StringId(3), DynastyId(1), Fixed32::from_int(1));
    const auto first = world.create_province(StringId(4), kPayer, Fixed32::from_int(1));
    const auto second = world.create_province(StringId(5), kPayer, Fixed32::from_int(1));
    for (const ProvinceId province : {other, first, second}) {
        REQUIRE(world.set_group_size(province, Group::Peasants, 1000));
    }
    const auto& rules = default_rules();
    const auto gross = compute_recruit_cap(rules, recruit_input(world, rules, first));
    REQUIRE(gross > 1);
    impose(world, quota(QuotaKind::Recruits, gross + 1U));
    impose(world, quota(QuotaKind::Money, 200));
    impose(world, quota(QuotaKind::Recruits, std::numeric_limits<std::int64_t>::max(), kFebruary, kMarch));
    CHECK(recruit_input(world, rules, first).quota_pending == 0);

    (void)world.advance_day();
    ProvinceRecruitInputs inputs(world, rules);
    CHECK(inputs.for_province(other).quota_pending == 0);
    CHECK(inputs.for_province(first).quota_pending == gross);
    CHECK(inputs.for_province(second).quota_pending == 1);
    CHECK(recruit_input(world, rules, second).quota_pending == 1);
    const auto explanation = explain_recruit_cap(world, rules, second);
    CHECK(explanation.node(explanation.find(term::kRecruitQuota)).value == -1);
    CHECK(step_province_recruits(world, rules, second).cap == gross - 1U);
}

TEST_CASE("imperial quotas: saves retain live quotas and the rolling outcomes and replay reconstructs them") {
    EconomyRules rules = default_rules();
    rules.recruit.quota_penalty_honor = 0;
    Simulation recorded = economy_sim(make_world(), rules);
    ReplayRecorder recorder(12, 156, recorded.world().today(), 10);
    const auto later = quota(QuotaKind::Money, 1, kFebruary, kMarch);
    REQUIRE(recorded.submit(later));
    for (std::size_t row = 0; row <= kQuotaOutcomeRingSize; ++row) {
        REQUIRE(recorded.submit(quota(QuotaKind::Recruits, 1)));
    }
    while (recorded.world().today() < kFebruary) {
        (void)recorded.tick();
        recorder.after_tick(recorded);
    }
    const auto& economy = recorded.world().economy();
    REQUIRE(economy.outcomes.size() == kQuotaOutcomeRingSize);
    CHECK(economy.outcomes.seq.front() == 1);
    CHECK(economy.outcomes.seq.back() == kQuotaOutcomeRingSize);
    CHECK(economy.outcomes.flags.back() == kQuotaOutcomeShort);
    CHECK(economy.quotas.quota_id == std::vector<std::uint32_t>{0});
    CHECK(economy.meta.next_outcome_seq == kQuotaOutcomeRingSize + 1);
    const std::vector pending{quota(QuotaKind::Recruits, 1, kFebruary, kMarch)};
    auto loaded = deserialize_save(serialize_save(recorded.world(), pending));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().world.compute_hash() == recorded.world().compute_hash());
    CHECK(loaded.value().world.economy() == economy);
    CHECK(loaded.value().pending_internal == pending);
    Simulation resumed = economy_sim(make_world(), rules);
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));
    resumed.run_days(kMarch - kFebruary);
    REQUIRE(recorded.submit(pending.front()));
    while (recorded.world().today() < kMarch) {
        (void)recorded.tick();
        recorder.after_tick(recorded);
    }
    CHECK(resumed.world().compute_hash() == recorded.world().compute_hash());
    CHECK(resumed.world().economy().outcomes.seq.back() == kQuotaOutcomeRingSize + 2);

    const auto log_bytes = recorded.command_log().serialize();
    const auto log = CommandLog::deserialize(log_bytes);
    REQUIRE(log.has_value());
    CHECK(log.value().serialize() == log_bytes);
    const auto replay = recorder.finish(recorded);
    const auto parsed = deserialize_replay(serialize_replay(replay));
    REQUIRE(parsed.has_value());
    CHECK(parsed.value().commands == replay.commands);
    REQUIRE(parsed.value().commands.size() == kQuotaOutcomeRingSize + 3);
    Simulation played = economy_sim(make_world(), rules);
    CHECK(play_replay(played, parsed.value()).ok);
    CHECK(played.world().compute_hash() == recorded.world().compute_hash());
    require_valid(played.world(), rules);
}
