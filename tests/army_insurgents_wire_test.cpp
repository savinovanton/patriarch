#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <span>
#include <type_traits>
#include <vector>

using namespace pat::sim;

static_assert(std::is_aggregate_v<cmd::SpawnInsurgents>);
static_assert(army::ArmyCommand<cmd::SpawnInsurgents>);

namespace {
cmd::SpawnInsurgents insurgents(std::uint8_t capture_fortress = 1) {
    return {ProvinceId(3), 27, {1200, 130, 40, 5}, 75, capture_fortress};
}

bool reads(const Command& command) {
    pat::core::ByteWriter out;
    write_command(out, command);
    pat::core::ByteReader input(out.data());
    Command decoded;
    return read_command(input, decoded) && input.at_end() && decoded == command;
}
}  // namespace

TEST_SUITE("army insurgents wire") {
    TEST_CASE("insurgents roundtrip through wire, log and pending save") {
        const Date date = Date::from_ymd(1703, 7, 1);
        const std::vector<Command> commands{{{}, insurgents(0)}, {{}, insurgents(1)}};
        CommandLog log;
        for (const auto& command : commands) {
            CHECK(static_cast<std::uint16_t>(type_of(command)) == 188);
            CHECK(to_string(type_of(command)) == "SpawnInsurgents");
            CHECK(reads(command));
            pat::core::ByteWriter out;
            write_command(out, command);
            for (std::size_t n = 0; n < out.size(); ++n) {
                pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(n));
                Command decoded;
                CHECK_FALSE(read_command(truncated, decoded));
            }
            log.append({date, CommandSource::Internal, Rejection::None, command});
        }
        const auto decoded_log = CommandLog::deserialize(log.serialize());
        REQUIRE(decoded_log);
        CHECK(decoded_log.value() == log);
        World world(date, 7);
        const auto saved = deserialize_save(serialize_save(world, commands));
        REQUIRE(saved);
        CHECK(saved.value().pending_internal == commands);
        CHECK(reads({{}, cmd::SpawnInsurgents{}}));
    }

    TEST_CASE("insurgents preserve the documented payload field order") {
        const auto spawn = insurgents();
        pat::core::ByteWriter out;
        write_command(out, {{}, spawn});
        pat::core::ByteReader input(out.data());
        std::uint16_t tag = 0;
        REQUIRE(read_command_tag(input, tag));
        CHECK(tag == 188);
        CHECK(input.u32() == DynastyId{}.value());
        CHECK(input.u32() == spawn.province.value());
        CHECK(input.u32() == spawn.incident_seq);
        for (const auto count : spawn.comp)
            CHECK(input.u32() == count);
        CHECK(input.u8() == spawn.quality);
        CHECK(input.u8() == spawn.capture_fortress);
        CHECK(input.ok());
        CHECK(input.at_end());
    }

    TEST_CASE("insurgent capture flags reject malformed wire") {
        for (const auto capture : {2, 255})
            CHECK_FALSE(reads({{}, insurgents(static_cast<std::uint8_t>(capture))}));
    }

    TEST_CASE("insurgents require an internal source and a system actor") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        const Command system{{}, insurgents()};
        const Command house{DynastyId(0), system.payload};
        for (const auto& command : {system, house}) {
            const auto result = validate(world, command, {}, CommandSource::External);
            REQUIRE_FALSE(result);
            CHECK(result.error().reason == Rejection::NotAuthorized);
            CHECK(result.error().code == static_cast<std::uint16_t>(army::ArmyDenial::NotSystem));
            CHECK(process_commands(world, {&command, 1}, CommandSource::External, log, {}).rejected == 1);
            CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
        }
        const auto result = validate(world, house, {}, CommandSource::Internal);
        REQUIRE_FALSE(result);
        CHECK(result.error().reason == Rejection::NotAuthorized);
    }
}
