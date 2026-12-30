#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <memory>
#include <span>
#include <vector>

using namespace pat::sim;

namespace {
army::BattleReport wire_report() {
    army::BattleReport report;
    report.seq = 19;
    report.date = Date::from_ymd(1703, 7, 1);
    report.province = ProvinceId(3);
    report.kind = army::BattleKind::Field;
    report.winner_side = 1;
    report.x = -37;
    report.p_win_pm = 403;
    report.roll = 957;
    report.retreat_to = ProvinceId(4);
    report.siege = 7;
    for (std::size_t i = 0; i < report.sides.size(); ++i) {
        auto& side = report.sides[i];
        const auto n = static_cast<std::uint32_t>(i);
        side.army = 100 + n;
        side.owner_kind = i == 0 ? army::OwnerKind::Dynasty : army::OwnerKind::Rebels;
        side.owner = DynastyId(2 + n);
        side.commander = CharacterId(20 + n);
        side.fate = static_cast<army::CommanderFate>(i);
        for (std::size_t branch = 0; branch < side.comp_before.size(); ++branch) {
            side.comp_before[branch] = 1000 + n + static_cast<std::uint32_t>(branch);
            side.losses[branch] = 10 + n + static_cast<std::uint32_t>(branch);
            side.counter_pm[branch] = 900 + static_cast<std::int32_t>(branch);
        }
        for (std::size_t mult = 0; mult < side.mult_pm.size(); ++mult) {
            side.mult_pm[mult] = 1000 + static_cast<std::int32_t>(mult);
        }
        side.base_power = 1234567890123LL + n;
        side.power = 2345678901234LL + n;
        side.morale_before = 7000 + static_cast<std::int32_t>(i);
        side.morale_after = 5000 + static_cast<std::int32_t>(i);
    }
    return report;
}
}  // namespace

TEST_SUITE("army battle wire") {
    TEST_CASE("resolve battle command, log and pending save preserve the report") {
        const auto report = wire_report();
        const Command command{{}, cmd::ResolveBattle{std::make_shared<const army::BattleReport>(report)}};
        CHECK(static_cast<std::uint16_t>(type_of(command)) == 186);
        CHECK(to_string(type_of(command)) == "ResolveBattle");
        pat::core::ByteWriter out;
        write_command(out, command);
        pat::core::ByteReader input(out.data());
        Command decoded;
        REQUIRE(read_command(input, decoded));
        CHECK(input.at_end());
        CHECK(decoded == command);
        CHECK(std::get<cmd::ResolveBattle>(decoded.payload).report !=
              std::get<cmd::ResolveBattle>(command.payload).report);
        for (std::size_t n = 0; n < out.size(); ++n) {
            pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(n));
            CHECK_FALSE(read_command(truncated, decoded));
        }
        CommandLog log;
        log.append({report.date, CommandSource::Internal, Rejection::None, command});
        const auto decoded_log = CommandLog::deserialize(log.serialize());
        REQUIRE(decoded_log);
        CHECK(decoded_log.value() == log);
        World world(report.date, 7);
        const std::vector<Command> pending{command};
        const auto saved = deserialize_save(serialize_save(world, pending));
        REQUIRE(saved);
        CHECK(saved.value().pending_internal == pending);
    }

    TEST_CASE("malformed reports and presence flags are rejected by the wire reader") {
        auto report = wire_report();
        for (const auto invalid : {0, 1, 2, 3}) {
            auto damaged = report;
            if (invalid == 0) {
                damaged.seq = 0;
            } else if (invalid == 1) {
                damaged.kind = static_cast<army::BattleKind>(255);
            } else if (invalid == 2) {
                damaged.sides[0].owner_kind = static_cast<army::OwnerKind>(255);
            } else {
                damaged.sides[1].fate = static_cast<army::CommanderFate>(255);
            }
            pat::core::ByteWriter out;
            write_command(out, {{}, cmd::ResolveBattle{std::make_shared<const army::BattleReport>(damaged)}});
            pat::core::ByteReader input(out.data());
            Command decoded;
            CHECK_FALSE(read_command(input, decoded));
        }
        pat::core::ByteWriter out;
        write_command_tag(out, 186);
        out.u32(DynastyId{}.value());
        out.u8(2);
        pat::core::ByteReader input(out.data());
        Command decoded;
        CHECK_FALSE(read_command(input, decoded));
    }

    TEST_CASE("null payload is safe and source restrictions match other system army commands") {
        const Command empty{{}, cmd::ResolveBattle{}};
        pat::core::ByteWriter out;
        write_command(out, empty);
        pat::core::ByteReader input(out.data());
        Command decoded;
        REQUIRE(read_command(input, decoded));
        CHECK(input.at_end());
        CHECK(decoded == empty);
        CHECK_FALSE(std::get<cmd::ResolveBattle>(decoded.payload).report);
        const Command nonempty{{},
                               cmd::ResolveBattle{std::make_shared<const army::BattleReport>(wire_report())}};
        CHECK_FALSE(empty == nonempty);

        World world(Date::from_ymd(1703, 7, 1), 7);
        const auto hash = world.compute_hash();
        CommandLog log;
        const Command system{{},
                             cmd::ResolveBattle{std::make_shared<const army::BattleReport>(wire_report())}};
        const Command house{DynastyId(0), system.payload};
        for (const auto& command : {system, house, empty}) {
            CHECK(process_commands(world, {&command, 1}, CommandSource::External, log, {}).rejected == 1);
            CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
            CHECK(world.compute_hash() == hash);
        }
        CHECK(process_commands(world, {&house, 1}, CommandSource::Internal, log, {}).rejected == 1);
        CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
        CHECK(world.compute_hash() == hash);
    }
}
