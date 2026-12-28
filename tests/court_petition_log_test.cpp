#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

using namespace pat::sim;

TEST_CASE("court petition log: stable tags, field order and truncation") {
    const std::array<Command, 2> commands{{
        {DynastyId{2},
         cmd::PetitionForOffice{0x01020304U, CharacterId{0x05060708U}, -2, court::kPetitionParty, 0x090A}},
        {DynastyId{2}, cmd::WithdrawPetition{0x01020304U, cmd::WithdrawPetition::kVacancyClosed}},
    }};
    const std::array<std::vector<std::uint8_t>, 2> bytes{{
        {0x83, 1,    2,    0,    0,    0,    4,    3,    2,    1, 8,    7,   6,
         5,    0xFE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 2, 0x0A, 0x09},
        {0x84, 1, 2, 0, 0, 0, 4, 3, 2, 1, 3},
    }};
    for (std::size_t i = 0; i < commands.size(); ++i) {
        CAPTURE(i);
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        CHECK(writer.data() == bytes[i]);
        Command decoded;
        pat::core::ByteReader reader(bytes[i]);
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

TEST_CASE("court petition log: reserved flags and unknown withdrawal reasons are malformed") {
    for (unsigned flags = 0; flags <= 255; ++flags) {
        const Command command{{},
                              cmd::PetitionForOffice{1, CharacterId{2}, 0, static_cast<std::uint8_t>(flags)}};
        pat::core::ByteWriter writer;
        write_command(writer, command);
        pat::core::ByteReader reader(writer.data());
        Command decoded;
        CHECK(read_command(reader, decoded) == ((flags & ~court::kPetitionParty) == 0));
    }
    for (unsigned reason = 0; reason <= 255; ++reason) {
        const Command command{{}, cmd::WithdrawPetition{1, static_cast<std::uint8_t>(reason)}};
        pat::core::ByteWriter writer;
        write_command(writer, command);
        pat::core::ByteReader reader(writer.data());
        Command decoded;
        CHECK(read_command(reader, decoded) == (reason >= cmd::WithdrawPetition::kVoluntary &&
                                                reason <= cmd::WithdrawPetition::kVacancyClosed));
    }
}

TEST_CASE("court petition log: internal and external commands retain rejected gameplay values") {
    const auto today = Date::from_ymd(1703, 5, 2);
    const Command accepted{DynastyId{2}, cmd::PetitionForOffice{7, CharacterId{9}, 100, 0}};
    CommandLog log;
    log.append({today, CommandSource::External, Rejection::None, accepted});
    log.append({today, CommandSource::External, Rejection::None, {DynastyId{2}, cmd::WithdrawPetition{7}}});
    log.append({today,
                CommandSource::Internal,
                Rejection::None,
                {{}, cmd::WithdrawPetition{8, cmd::WithdrawPetition::kCandidateLeft}}});
    log.append({today,
                CommandSource::Internal,
                Rejection::None,
                {{}, cmd::WithdrawPetition{9, cmd::WithdrawPetition::kVacancyClosed}}});
    log.append({today,
                CommandSource::External,
                Rejection::InvalidArgument,
                {{}, cmd::PetitionForOffice{0, CharacterId{}, std::numeric_limits<std::int64_t>::min(), 0}}});
    log.append({today,
                CommandSource::Internal,
                Rejection::InvalidArgument,
                {{},
                 cmd::PetitionForOffice{0xFFFFFFFFU,
                                        CharacterId{0xFFFFFFFEU},
                                        std::numeric_limits<std::int64_t>::max(),
                                        court::kPetitionParty,
                                        65535}}});
    log.append({today,
                CommandSource::External,
                Rejection::InvalidArgument,
                {DynastyId{2}, cmd::WithdrawPetition{0}}});
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    const std::vector<Command> replay_input{accepted, {DynastyId{2}, cmd::WithdrawPetition{7}}};
    CHECK(decoded.value().external_commands_on(today) == replay_input);
}

TEST_CASE("court petition log: influence is an unrestricted unsigned wire field") {
    for (const std::uint16_t amount :
         {std::uint16_t{0}, std::uint16_t{3000}, std::uint16_t{3001}, std::uint16_t{65535}}) {
        const Command command{DynastyId{2}, cmd::PetitionForOffice{1, CharacterId{2}, 0, 0, amount}};
        pat::core::ByteWriter writer;
        write_command(writer, command);
        pat::core::ByteReader reader(writer.data());
        Command decoded;
        REQUIRE(read_command(reader, decoded));
        CHECK(reader.at_end());
        CHECK(decoded == command);
    }
}
