#include "pat/core/string_interner.hpp"
#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace pat::sim;

TEST_CASE("denunciation command log: stable tags and payloads") {
    const std::vector<Command> commands{
        {{}, cmd::AdjustSuspicion{DynastyId{0x01020304U}, -2, 0x0506, -1}},
        {{}, cmd::Denounce{0x01020304U, DynastyId{0x05060708U}}},
        {{}, cmd::ResolveDenunciation{0x01020304U, 0x05, 0x0607, 0x0809, 0x0A}},
    };
    const std::vector<std::vector<std::uint8_t>> bytes{
        {0x93,
         0x01,
         0xFF,
         0xFF,
         0xFF,
         0xFF,
         0x04,
         0x03,
         0x02,
         0x01,
         0xFE,
         0xFF,
         0xFF,
         0xFF,
         0x06,
         0x05,
         0xFF},
        {0x94, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x04, 0x03, 0x02, 0x01, 0x08, 0x07, 0x06, 0x05},
        {0xA2, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x04, 0x03, 0x02, 0x01, 0x05, 0x07, 0x06, 0x09, 0x08, 0x0A},
    };
    for (std::size_t i = 0; i < commands.size(); ++i) {
        CAPTURE(i);
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        CHECK(writer.data() == bytes[i]);
        pat::core::ByteReader reader(bytes[i]);
        Command decoded;
        REQUIRE(read_command(reader, decoded));
        CHECK(reader.at_end());
        CHECK(decoded == commands[i]);
        const auto full = std::span<const std::uint8_t>(bytes[i]);
        for (std::size_t size = 0; size < full.size(); ++size) {
            CAPTURE(size);
            pat::core::ByteReader truncated(full.first(size));
            CHECK_FALSE(read_command(truncated, decoded));
        }
    }
}

TEST_CASE("denunciation command log: rejected arguments survive serialization") {
    constexpr auto today = Date::from_ymd(1703, 5, 2);
    CommandLog log;
    log.append({today,
                CommandSource::Internal,
                Rejection::InvalidArgument,
                {{}, cmd::AdjustSuspicion{DynastyId{7}, -123, 65535, -128}}});
    log.append({today,
                CommandSource::External,
                Rejection::NotAuthorized,
                {DynastyId{2}, cmd::Denounce{0xFFFFFFFFU, DynastyId{9}}}});
    log.append({today,
                CommandSource::Internal,
                Rejection::InvalidArgument,
                {{}, cmd::ResolveDenunciation{0xFFFFFFFFU, 255, 65535, 65535, 255}}});
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    CHECK(decoded.value().external_commands_on(today).empty());
}