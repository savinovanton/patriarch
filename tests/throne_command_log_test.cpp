#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <vector>

using namespace pat::sim;

TEST_CASE("throne command log: stable tags and payload bytes") {
    const CharacterId claimant{0x01020304U};
    const DynastyId house{2};
    const std::array<Command, 4> commands{{
        {house, cmd::PressClaim{claimant, crisis::ClaimBasis::Marriage, crisis::kClaimBySystem}},
        {house, cmd::WithdrawClaim{claimant, 4}},
        {house, cmd::SupportClaim{claimant, 1}},
        {{}, cmd::TransferThrone{{}, 5, 90, crisis::InterregnumReason::HouseDispute}},
    }};
    const std::array<std::vector<std::uint8_t>, 4> bytes{{
        {0x95, 1, 2, 0, 0, 0, 4, 3, 2, 1, 3, 1},
        {0x96, 1, 2, 0, 0, 0, 4, 3, 2, 1, 4},
        {0x97, 1, 2, 0, 0, 0, 4, 3, 2, 1, 1},
        {0x9E, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 5, 90, 0, 4},
    }};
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

        auto truncated = bytes[i];
        truncated.pop_back();
        pat::core::ByteReader short_reader(truncated);
        CHECK_FALSE(read_command(short_reader, decoded));
    }
}

TEST_CASE("throne command log: rejected arguments remain readable without entering replay input") {
    const Date today = Date::from_ymd(1703, 5, 20);
    const CharacterId claimant{7};
    const DynastyId house{2};
    const Command accepted{house, cmd::SupportClaim{claimant, 1}};
    CommandLog log;
    log.append({today, CommandSource::External, Rejection::None, accepted});
    log.append({today,
                CommandSource::External,
                Rejection::InvalidArgument,
                {house, cmd::PressClaim{claimant, static_cast<crisis::ClaimBasis>(0xFF), 0xFF}}});
    log.append({today,
                CommandSource::Internal,
                Rejection::InvalidArgument,
                {{}, cmd::TransferThrone{{}, 5, 90, static_cast<crisis::InterregnumReason>(0xFF)}}});

    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    const std::vector<Command> replay_input{accepted};
    CHECK(decoded.value().external_commands_on(today) == replay_input);
}
