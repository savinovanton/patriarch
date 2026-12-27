#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

using namespace pat::sim;

namespace {

constexpr auto kToday = Date::from_ymd(1703, 5, 20);
constexpr DynastyId kHouse{2};
constexpr crisis::PlotId kPlot = 0x01020304U;
constexpr cmd::ResolveCoup kResult{kPlot,
                                   crisis::CoupOutcome::Failed,
                                   2,
                                   998,
                                   291,
                                   564,
                                   {0x01020304,
                                    -2,
                                    0,
                                    std::numeric_limits<std::int32_t>::max(),
                                    std::numeric_limits<std::int32_t>::min(),
                                    1,
                                    2000,
                                    -3000,
                                    0x10203040}};

}  // namespace

TEST_CASE("coup command log: stable tags, signed terms and truncated payloads") {
    const std::array<Command, 2> commands{{{kHouse, cmd::ExecuteCoup{kPlot}}, {{}, kResult}}};
    constexpr std::array<std::string_view, 2> names{"ExecuteCoup", "ResolveCoup"};
    const std::array<std::vector<std::uint8_t>, 2> bytes{{
        {0x9C, 1, 2, 0, 0, 0, 4, 3, 2, 1},
        {0x9D, 1, 0xFF, 0xFF, 0xFF, 0xFF, 4,    3,    2,    1,    3,    2,    0xE6, 3,
         0x23, 1, 0x34, 2,    4,    3,    2,    1,    0xFE, 0xFF, 0xFF, 0xFF, 0,    0,
         0,    0, 0xFF, 0xFF, 0xFF, 0x7F, 0,    0,    0,    0x80, 1,    0,    0,    0,
         0xD0, 7, 0,    0,    0x48, 0xF4, 0xFF, 0xFF, 0x40, 0x30, 0x20, 0x10},
    }};

    for (std::size_t i = 0; i < commands.size(); ++i) {
        CAPTURE(i);
        CHECK(to_string(type_of(commands[i])) == names[i]);
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        CHECK(writer.data() == bytes[i]);

        pat::core::ByteReader reader(bytes[i]);
        Command decoded;
        REQUIRE(read_command(reader, decoded));
        CHECK(reader.at_end());
        CHECK(decoded == commands[i]);

        const std::span<const std::uint8_t> payload(bytes[i]);
        for (std::size_t length = 0; length < payload.size(); ++length) {
            CAPTURE(length);
            pat::core::ByteReader truncated(payload.first(length));
            CHECK_FALSE(read_command(truncated, decoded));
        }
    }
}

TEST_CASE("coup command log: rejected arguments stay readable and are excluded from replay input") {
    const Command accepted{kHouse, cmd::ExecuteCoup{kPlot}};
    const Command rejected_order{kHouse, cmd::ExecuteCoup{0}};
    auto invalid = kResult;
    invalid.outcome = static_cast<crisis::CoupOutcome>(255);
    invalid.severity = 254;
    invalid.roll = 65535;
    invalid.p_success = 5000;
    invalid.p_partial = 4500;

    CommandLog log;
    log.append({kToday, CommandSource::External, Rejection::None, accepted});
    log.append({kToday, CommandSource::Internal, Rejection::None, {{}, kResult}});
    log.append({kToday, CommandSource::External, Rejection::UnknownEntity, rejected_order});
    log.append({kToday, CommandSource::Internal, Rejection::InvalidArgument, {{}, invalid}});
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    CHECK(decoded.value().external_commands_on(kToday) == std::vector<Command>{accepted});
}
