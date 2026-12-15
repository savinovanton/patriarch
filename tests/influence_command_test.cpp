#include "pat/core/rng.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/influence_rules.hpp"
#include "pat/sim/influence_systems.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

namespace {
using namespace pat::sim;

struct InfluenceFixture {
    World world{Date::from_ymd(1703, 1, 1), 769};
    DynastyId dynasty;

    InfluenceFixture() {
        REQUIRE(world.enable_dynasty_mode());
        dynasty = world.create_dynasty({});
    }

    Command adjustment(std::int32_t delta, InfluenceReason reason = InfluenceReason::Scenario) const {
        return Command{{}, cmd::AdjustInfluence{dynasty, delta, reason}};
    }

    void execute(const Command& command) {
        REQUIRE(validate(world, command).has_value());
        apply(world, command);
    }
};
}  // namespace

TEST_CASE_FIXTURE(InfluenceFixture, "influence command: stable tag and validation reject malformed changes") {
    const auto command = adjustment(1);
    CHECK(static_cast<std::uint16_t>(type_of(command)) == 28);
    CHECK(to_string(type_of(command)) == "AdjustInfluence");
    CHECK(validate(world, command).has_value());
    const auto rejects = [&](const World& state, const Command& candidate, Rejection reason) {
        const auto before = state.compute_hash();
        const auto result = validate(state, candidate);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().reason == reason);
        CHECK(state.compute_hash() == before);
    };
    rejects(world, Command{dynasty, command.payload}, Rejection::NotAuthorized);
    World legacy{world.today(), 769};
    (void)legacy.create_dynasty({});
    rejects(legacy, command, Rejection::InvalidState);
    rejects(world, Command{{}, cmd::AdjustInfluence{DynastyId(99), 1}}, Rejection::UnknownEntity);
    for (const auto delta : {0,
                             30001,
                             -30001,
                             std::numeric_limits<std::int32_t>::min(),
                             std::numeric_limits<std::int32_t>::max()}) {
        rejects(world, adjustment(delta), Rejection::InvalidArgument);
    }
    rejects(world, adjustment(1, static_cast<InfluenceReason>(0)), Rejection::InvalidArgument);
    rejects(world, adjustment(1, static_cast<InfluenceReason>(65535)), Rejection::InvalidArgument);
    CHECK(validate(world, adjustment(kMaxInfluenceX100)).has_value());
    CHECK(validate(world, adjustment(-kMaxInfluenceX100)).has_value());
}

TEST_CASE_FIXTURE(InfluenceFixture, "influence command: model clamps, logs applied deltas and survives Die") {
    std::array<CharacterId, 8> members;
    for (auto& member : members) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        member = world.create_character(init);
        REQUIRE(member.valid());
    }
    std::int32_t balance = 0;
    std::int64_t net = 0;
    std::vector<InfluenceLogEntry> log;
    pat::core::Pcg32 random(769, 41);
    for (std::size_t step = 0; step < 512; ++step) {
        const auto delta = step % 8 == 0   ? kMaxInfluenceX100
                           : step % 8 == 1 ? -kMaxInfluenceX100
                                           : static_cast<std::int32_t>(random.bounded(60001)) - 30000;
        const auto reason = step % 3 == 0 ? InfluenceReason::Monthly : InfluenceReason::Scenario;
        const auto after = std::clamp(balance + delta, 0, kMaxInfluenceX100);
        const auto applied = after - balance;
        if (delta != 0) {
            if (step % 2 == 0) {
                execute(adjustment(delta, reason));
            } else {
                CHECK(world.add_influence(dynasty, delta, reason) == applied);
            }
        }
        net += applied;
        balance = after;
        if (applied != 0 && reason != InfluenceReason::Monthly) {
            if (log.size() == kInfluenceLogSize) {
                log.erase(log.begin());
            }
            log.push_back({world.today(), dynasty, applied, reason});
        }
        if (step < members.size()) {
            execute(Command{{}, cmd::Die{members[step], CauseOfDeath::Illness}});
        }
        CHECK(world.influence_x100(dynasty) == balance);
        CHECK(net == balance);
        CHECK(world.influence_x100(dynasty) >= 0);
        const auto& actual = world.influence_state().log;
        REQUIRE(actual.size() == log.size());
        CHECK(std::equal(actual.begin(), actual.end(), log.begin()));
        CHECK(world.check_invariants().empty());
        (void)world.advance_day();
    }
    CHECK(world.living().empty());
    CHECK(log.size() == kInfluenceLogSize);
}

TEST_CASE_FIXTURE(InfluenceFixture, "influence command: exact wire layout, log and pending save roundtrip") {
    const auto command = adjustment(-1234, InfluenceReason::PetitionPush);
    pat::core::ByteWriter out;
    write_command(out, command);
    const std::vector<std::uint8_t> expected{28, 255, 255, 255, 255, 0, 0, 0, 0, 46, 251, 255, 255, 45, 1};
    CHECK(out.data() == expected);
    Command decoded;
    pat::core::ByteReader in(out.data());
    REQUIRE(read_command(in, decoded));
    CHECK(in.at_end());
    CHECK(decoded == command);
    for (std::size_t size = 0; size < expected.size(); ++size) {
        pat::core::ByteReader truncated(std::span<const std::uint8_t>(expected).first(size));
        CHECK_FALSE(read_command(truncated, decoded));
    }
    CommandLog log;
    log.append({world.today(), CommandSource::Internal, Rejection::None, command});
    auto restored_log = CommandLog::deserialize(log.serialize());
    REQUIRE(restored_log.has_value());
    CHECK(restored_log.value() == log);
    execute(adjustment(3000, InfluenceReason::Start));
    const std::array pending{command, adjustment(30000, InfluenceReason::Event)};
    auto loaded = deserialize_save(serialize_save(world, pending));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().world.compute_hash() == world.compute_hash());
    REQUIRE(loaded.value().pending_internal.size() == pending.size());
    for (std::size_t i = 0; i < pending.size(); ++i) {
        CHECK(loaded.value().pending_internal[i] == pending[i]);
        execute(pending[i]);
        REQUIRE(validate(loaded.value().world, pending[i]).has_value());
        apply(loaded.value().world, pending[i]);
    }
    CHECK(loaded.value().world.compute_hash() == world.compute_hash());
}

TEST_CASE_FIXTURE(InfluenceFixture,
                  "influence system: monthly income queues in dynasty order and survives save") {
    const auto rules = InfluenceRules::defaults();
    const auto marriage = MarriageRules::defaults();
    const auto other = world.create_dynasty({});
    const auto capped = world.create_dynasty({});
    const auto boundary = Date::from_ymd(1703, 2, 1);

    world.add_honor(dynasty, marriage.ranks.min_honor[2]);
    world.set_dynasty_unity(dynasty, pat::core::Fixed32::from_int(58));
    REQUIRE(world.set_court_favor(court::Favor{.dynasty = dynasty, .favor_x100 = 6200}));
    const auto add_office = [&](DynastyId house, court::OfficeTypeId type) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        const auto holder = world.create_character(init);
        REQUIRE(holder.valid());
        court::Office office;
        office.type = type;
        office.holder = holder;
        office.since = world.today();
        REQUIRE(world.add_court_office(office));
    };
    add_office(dynasty, 11);
    add_office(other, 1);
    const auto other_start = influence_cap(world, rules, marriage, other) + 1000;
    const auto capped_start = influence_cap(world, rules, marriage, capped);
    REQUIRE(world.add_influence(other, other_start, InfluenceReason::Start) == other_start);
    REQUIRE(world.add_influence(capped, capped_start, InfluenceReason::Start) == capped_start);

    const auto forecast = influence_income_all(world, rules, marriage);
    REQUIRE(forecast.size() == 3);
    for (const auto house : {dynasty, other, capped}) {
        CHECK(forecast[house.index()] == influence_income(world, rules, marriage, house));
    }
    CHECK(forecast[dynasty.index()].delta_x100 == 332);
    CHECK(forecast[other.index()].delta_x100 == -150);
    CHECK(forecast[capped.index()].delta_x100 == 0);

    Simulation continuous(world);
    install_influence_systems(continuous, rules, marriage);
    const auto rng = world.compute_hash().rng;
    continuous.run_days(static_cast<int>(boundary - world.today()) - 1);
    CHECK(continuous.pending_internal().empty());
    CHECK(continuous.command_log().size() == 0);
    const auto& monthly = continuous.tick();
    CHECK(monthly.date == boundary);
    CHECK(monthly.events.new_month);
    CHECK(monthly.internal_commands.applied == 0);
    CHECK(continuous.world().influence_x100(dynasty) == 0);
    CHECK(continuous.world().influence_x100(other) == other_start);
    const std::array expected{adjustment(332, InfluenceReason::Monthly),
                              Command{{}, cmd::AdjustInfluence{other, -150, InfluenceReason::Monthly}}};
    CHECK(std::ranges::equal(continuous.pending_internal(), expected));

    auto loaded = deserialize_save(serialize_save(continuous.world(), continuous.pending_internal()));
    REQUIRE(loaded.has_value());
    CHECK(std::ranges::equal(loaded.value().pending_internal, expected));
    Simulation resumed(world);
    install_influence_systems(resumed, rules, marriage);
    resumed.restore_state(std::move(loaded.value().world), std::move(loaded.value().pending_internal));

    CHECK(continuous.tick().internal_commands.applied == expected.size());
    CHECK(resumed.tick().internal_commands.applied == expected.size());
    CHECK(continuous.pending_internal().empty());
    CHECK(resumed.pending_internal().empty());
    CHECK(resumed.world().influence_x100(dynasty) == 332);
    CHECK(resumed.world().influence_x100(other) == other_start - 150);
    CHECK(resumed.world().influence_x100(capped) == capped_start);
    CHECK(resumed.world().influence_state().log == world.influence_state().log);
    CHECK(resumed.world().compute_hash() == continuous.world().compute_hash());

    const auto next_boundary = Date::from_ymd(1703, 3, 1);
    const auto days = static_cast<int>(next_boundary - continuous.world().today()) + 1;
    continuous.run_days(days);
    resumed.run_days(days);
    CHECK(resumed.command_log() == continuous.command_log());
    CHECK(resumed.world().compute_hash() == continuous.world().compute_hash());
    CHECK(resumed.world().compute_hash().rng == rng);
    CHECK(resumed.world().check_invariants().empty());
}

TEST_CASE_FIXTURE(InfluenceFixture,
                  "influence command: fifty years leave finance balances and hashes unchanged") {
    REQUIRE(world.enable_economy());
    REQUIRE(world.post_money(economy::AccountRef::of(dynasty), economy::LedgerCode::Adjustment, 123456) ==
            123456);
    World control = world;
    for (int month = 0; month < 50 * 12; ++month) {
        execute(adjustment(372, InfluenceReason::Monthly));
        execute(adjustment(-300, InfluenceReason::GiftToMember));
        const int next_month = month + 1;
        const auto target = Date::from_ymd(1703 + next_month / 12, 1 + next_month % 12, 1);
        while (world.today() < target) {
            (void)world.advance_day();
            (void)control.advance_day();
        }
    }
    CHECK(world.economy() == control.economy());
    CHECK(world.economy_hash_parts() == control.economy_hash_parts());
    const auto changed = world.compute_hash();
    const auto unchanged = control.compute_hash();
    CHECK(changed.calendar == unchanged.calendar);
    CHECK(changed.rng == unchanged.rng);
    CHECK(changed.dynasties == unchanged.dynasties);
    CHECK(changed.provinces == unchanged.provinces);
    CHECK(changed.characters == unchanged.characters);
    for (std::size_t part = 0; part < changed.ext.size(); ++part) {
        if (part != static_cast<std::size_t>(ExtPart::Influence)) {
            CHECK(changed.ext[part] == unchanged.ext[part]);
        }
    }
    CHECK(changed.ext[static_cast<std::size_t>(ExtPart::Influence)] != 0);
    CHECK(world.check_invariants().empty());
}
