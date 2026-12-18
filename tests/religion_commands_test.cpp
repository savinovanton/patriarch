#include "pat/sim/command_log.hpp"
#include "pat/sim/religion/commands.hpp"

#include <doctest/doctest.h>

#include <array>

using namespace pat::sim;

TEST_CASE("religion commands: AdjustFaithShare has a stable wire tag and signed adjustment") {
    const Command command{{}, cmd::AdjustFaithShare{ProvinceId{0x01020304U}, 2, -300, 8}};
    CHECK(to_string(type_of(command)) == "AdjustFaithShare");
    pat::core::ByteWriter writer;
    write_command(writer, command);
    const std::vector<std::uint8_t> expected = {
        0xde, 1, 0xff, 0xff, 0xff, 0xff, 4, 3, 2, 1, 2, 0xd4, 0xfe, 8, 0};
    REQUIRE(writer.data() == expected);
    pat::core::ByteReader reader(writer.data());
    Command decoded;
    REQUIRE(read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == command);
    auto truncated = expected;
    truncated.pop_back();
    pat::core::ByteReader short_reader(truncated);
    CHECK_FALSE(read_command(short_reader, decoded));
}

TEST_CASE("religion commands: only internal system events can move provincial shares") {
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId(10));
    const auto province =
        world.create_province(pat::core::StringId(20), house, pat::core::Fixed32::from_int(100));
    REQUIRE(province.valid());
    const std::array<Command, 1> event{{{{}, cmd::AdjustFaithShare{province, 2, 105}}}};
    CommandLog log;
    CHECK(process_commands(world, event, CommandSource::Internal, log).rejected == 1);
    REQUIRE(world.enable_religion(religion::ReligionRules::defaults()));
    const auto before = world.compute_hash();
    CHECK(process_commands(world, event, CommandSource::External, log).rejected == 1);
    REQUIRE(log.entries().back().outcome == Rejection::NotAuthorized);
    const std::array<Command, 4> invalid{{
        {house, cmd::AdjustFaithShare{province, 2, 105}},
        {{}, cmd::AdjustFaithShare{ProvinceId{42}, 2, 105}},
        {{}, cmd::AdjustFaithShare{province, 99, 105}},
        {{}, cmd::AdjustFaithShare{province, 2, 105, 0}},
    }};
    CHECK(process_commands(world, invalid, CommandSource::Internal, log).rejected == invalid.size());
    CHECK(world.compute_hash() == before);
    REQUIRE(process_commands(world, event, CommandSource::Internal, log).applied == 1);
    CHECK(world.province_faith(province).share_pm[1] == 105);
    CHECK(log.external_commands_on(world.today()).empty());
    const auto restored = CommandLog::deserialize(log.serialize());
    REQUIRE(restored);
    CHECK(restored.value() == log);
}
