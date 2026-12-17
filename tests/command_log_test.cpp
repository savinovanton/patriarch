#include "pat/core/hash_stream.hpp"
#include "pat/sim/command_log.hpp"

#include <doctest/doctest.h>

#include <span>
#include <string>
#include <vector>

using namespace pat::sim;
using pat::core::ByteReader;
using pat::core::ByteWriter;

namespace {

std::vector<Command> sample_commands() {
    cmd::CreateCharacter child;
    child.dynasty = DynastyId(3);
    child.birth_date = Date::from_ymd(1702, 12, 31);
    child.sex = Sex::Female;
    child.father = CharacterId(7);
    child.mother = CharacterId();
    return {
        Command{DynastyId(1), cmd::SetProvinceOwner{ProvinceId(5), DynastyId(2)}},
        Command{DynastyId(3), child},
        Command{DynastyId(), cmd::KillCharacter{CharacterId(9)}},
        Command{DynastyId(2), cmd::SetDynastyHead{DynastyId(2), CharacterId(11)}},
        Command{DynastyId(), cmd::AdjustHonor{DynastyId(4), -250}},
    };
}

CommandLog sample_log() {
    CommandLog log;
    Date day = Date::from_ymd(1703, 1, 1);
    int i = 0;
    for (const Command& c : sample_commands()) {
        LoggedCommand e;
        e.date = day + i;
        e.source = (i % 2 == 0) ? CommandSource::External : CommandSource::Internal;
        e.outcome = (i == 3) ? Rejection::NotAuthorized : Rejection::None;
        e.command = c;
        log.append(e);
        ++i;
    }
    return log;
}

}  // namespace

TEST_CASE("byte io: round trip of every width") {
    ByteWriter w;
    w.u8(0xAB);
    w.u16(0xBEEF);
    w.u32(0xDEADBEEFU);
    w.u64(0x0123456789ABCDEFULL);
    w.i32(-123456);
    w.i64(-9876543210LL);
    w.boolean(true);
    const std::uint8_t raw[3] = {1, 2, 3};
    w.bytes(raw);

    // Little-endian layout is part of the file formats.
    CHECK(w.data()[1] == 0xEF);
    CHECK(w.data()[2] == 0xBE);

    ByteReader r(w.data());
    CHECK(r.u8() == 0xAB);
    CHECK(r.u16() == 0xBEEF);
    CHECK(r.u32() == 0xDEADBEEFU);
    CHECK(r.u64() == 0x0123456789ABCDEFULL);
    CHECK(r.i32() == -123456);
    CHECK(r.i64() == -9876543210LL);
    CHECK(r.boolean());
    const auto tail = r.bytes(3);
    CHECK(tail.size() == 3);
    CHECK(tail[2] == 3);
    CHECK(r.ok());
    CHECK(r.at_end());
}

TEST_CASE("byte io: reading past the end fails safely") {
    ByteWriter w;
    w.u16(7);
    ByteReader r(w.data());
    CHECK(r.u32() == 0);  // not enough bytes
    CHECK_FALSE(r.ok());
    CHECK(r.u8() == 0);  // stays failed
    CHECK(r.bytes(1).empty());
}

TEST_CASE("command log: single commands round trip") {
    for (const Command& original : sample_commands()) {
        ByteWriter w;
        write_command(w, original);
        ByteReader r(w.data());
        Command decoded;
        REQUIRE(read_command(r, decoded));
        CHECK(r.at_end());
        CHECK(decoded == original);
    }
}

TEST_CASE("command log: unknown tags and truncated commands are rejected") {
    {
        ByteWriter w;
        w.u8(99);  // no such command
        w.u32(0);
        ByteReader r(w.data());
        Command decoded;
        CHECK_FALSE(read_command(r, decoded));
    }
    {
        ByteWriter w;
        write_command(w, sample_commands()[1]);
        std::vector<std::uint8_t> bytes = w.data();
        bytes.pop_back();
        ByteReader r(bytes);
        Command decoded;
        CHECK_FALSE(read_command(r, decoded));
    }
    {
        ByteWriter w;  // invalid sex value
        w.u8(static_cast<std::uint8_t>(CommandType::CreateCharacter));
        w.u32(0);
        w.u32(0);
        w.i32(0);
        w.u8(5);
        w.u32(0);
        w.u32(0);
        ByteReader r(w.data());
        Command decoded;
        CHECK_FALSE(read_command(r, decoded));
    }
}

TEST_CASE("command log: game start commands use the documented wire layout") {
    cmd::FoundDynasty founding;
    founding.custom.surname = "\xD0\xAF";
    founding.custom.house_genitive = "B";
    founding.custom.look = 5;
    founding.custom.coat = 7;
    founding.founder_name = 0x0201;
    founding.father_name = 0x0403;
    founding.faith = 6;
    founding.province = ProvinceId(0x0B0A0908);
    founding.family = 0;
    const Command found{DynastyId(0x11223344), founding};
    const Command select{DynastyId(0x11223344), cmd::SetPlayerDynasty{DynastyId(0x0F0E0D0C)}};

    ByteWriter w;
    write_command(w, found);
    write_command(w, select);
    const std::vector<std::uint8_t> expected = {
        0xA8, 1,    0x44, 0x33, 0x22, 0x11,                  // FoundDynasty tag and actor
        2,    0xD0, 0xAF, 1,    'B',  0,                     // surname, house_genitive, empty motto
        1,    2,    3,    4,    5,    6,    7,               // names, look, faith, coat
        8,    9,    10,   11,   0,                           // province, family
        0xA9, 1,    0x44, 0x33, 0x22, 0x11, 12, 13, 14, 15,  // SetPlayerDynasty
    };
    CHECK(w.data() == expected);

    ByteReader r(expected);
    Command decoded;
    REQUIRE(read_command(r, decoded));
    CHECK(decoded == found);
    REQUIRE(read_command(r, decoded));
    CHECK(decoded == select);
    CHECK(r.at_end());
}

TEST_CASE("command log: FoundDynasty enforces text lengths") {
    cmd::FoundDynasty founding;
    founding.custom.surname.assign(game::kMaxSurnameBytes, 'S');
    founding.custom.house_genitive.assign(game::kMaxHouseGenitiveBytes, 'H');
    founding.custom.motto.assign(game::kMaxMottoBytes, 'M');
    const Command original{DynastyId(), founding};
    ByteWriter w;
    write_command(w, original);

    ByteReader r(w.data());
    Command decoded;
    REQUIRE(read_command(r, decoded));
    CHECK(decoded == original);
    CHECK(r.at_end());

    constexpr std::size_t surname_length_pos = 2 + 4;  // tag and actor
    constexpr std::size_t house_length_pos = surname_length_pos + 1 + game::kMaxSurnameBytes;
    constexpr std::size_t motto_length_pos = house_length_pos + 1 + game::kMaxHouseGenitiveBytes;
    for (const auto pos : {surname_length_pos, house_length_pos, motto_length_pos}) {
        auto bytes = w.data();
        ++bytes[pos];
        ByteReader oversized(bytes);
        CHECK_FALSE(read_command(oversized, decoded));

        ByteReader truncated(std::span<const std::uint8_t>(w.data()).first(pos + 2));
        CHECK_FALSE(read_command(truncated, decoded));
    }
}

TEST_CASE("command log: oversized founder text keeps a rejected entry readable") {
    cmd::FoundDynasty founding;
    founding.custom.surname.assign(game::kMaxSurnameBytes + 1, 'S');
    founding.custom.house_genitive.assign(game::kMaxHouseGenitiveBytes + 1, 'H');
    founding.custom.motto.assign(256, 'M');
    const auto day = Date::from_ymd(1703, 1, 1);
    const Command select{DynastyId(), cmd::SetPlayerDynasty{DynastyId(3)}};
    CommandLog log;
    log.append({day, CommandSource::External, Rejection::InvalidArgument, Command{DynastyId(), founding}});
    log.append({day, CommandSource::External, Rejection::None, select});

    const auto bytes = log.serialize();
    const auto decoded = CommandLog::deserialize(bytes);
    REQUIRE(decoded.has_value());
    const auto& restored = decoded.value();
    REQUIRE(restored.size() == 2);
    CHECK(restored == log);
    CHECK(restored.entries()[0].outcome == Rejection::InvalidArgument);
    const auto& custom = std::get<cmd::FoundDynasty>(restored.entries()[0].command.payload).custom;
    const std::string invalid_text(1, char{0});
    CHECK(custom.surname == invalid_text);
    CHECK(custom.house_genitive == invalid_text);
    CHECK(custom.motto == invalid_text);
    CHECK(restored.external_commands_on(day) == std::vector<Command>{select});
    CHECK(restored.serialize() == bytes);
}

TEST_CASE("command log: emperor illness payload uses its reserved realm state kind") {
    cmd::SetRealmState illness;
    illness.kind = cmd::SetRealmState::kIllness;
    illness.emperor = CharacterId(0x01020304U);
    illness.illness = crisis::Illness::Grave;
    const Command original{DynastyId(), illness};

    ByteWriter w;
    write_command(w, original);
    const std::vector<std::uint8_t> expected = {
        0x90,
        0x01,  // CommandType::SetRealmState
        0xFF,
        0xFF,
        0xFF,
        0xFF,  // System actor
        0x03,  // Illness kind
        0x04,
        0x03,
        0x02,
        0x01,  // Emperor id
        0x02,  // Grave
    };
    CHECK(w.data() == expected);

    ByteReader r(expected);
    Command decoded;
    REQUIRE(read_command(r, decoded));
    CHECK(r.at_end());
    CHECK(decoded == original);

    auto malformed = expected;
    malformed.back() = 0x03;  // Out-of-range illness
    ByteReader invalid_illness(malformed);
    REQUIRE(read_command(invalid_illness, decoded));
    CHECK(std::get<cmd::SetRealmState>(decoded.payload).illness == static_cast<crisis::Illness>(3));
    LoggedCommand rejected;
    rejected.date = Date::from_ymd(1703, 5, 1);
    rejected.source = CommandSource::Internal;
    rejected.outcome = Rejection::InvalidArgument;
    rejected.command = decoded;
    CommandLog log;
    log.append(rejected);
    const auto restored = CommandLog::deserialize(log.serialize());
    REQUIRE(restored.has_value());
    CHECK(restored.value() == log);

    malformed = expected;
    malformed[6] = 0x01;  // Reserved Init kind
    ByteReader invalid_kind(malformed);
    CHECK_FALSE(read_command(invalid_kind, decoded));

    malformed = expected;
    malformed.pop_back();
    ByteReader truncated(malformed);
    CHECK_FALSE(read_command(truncated, decoded));
}

TEST_CASE("command log: serialization round trip preserves everything") {
    const CommandLog original = sample_log();
    const std::vector<std::uint8_t> bytes = original.serialize();

    const auto decoded = CommandLog::deserialize(bytes);
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == original);
    CHECK(decoded.value().serialize() == bytes);  // canonical form

    const CommandLog empty;
    const auto empty_decoded = CommandLog::deserialize(empty.serialize());
    REQUIRE(empty_decoded.has_value());
    CHECK(empty_decoded.value().size() == 0);
}

TEST_CASE("command log: damaged input is detected") {
    const std::vector<std::uint8_t> good = sample_log().serialize();

    // Any single flipped bit is caught by the checksum.
    for (std::size_t i = 0; i < good.size(); i += 3) {
        std::vector<std::uint8_t> bad = good;
        bad[i] ^= 0x10;
        CHECK_FALSE(CommandLog::deserialize(bad).has_value());
    }
    // Truncation anywhere is caught.
    for (std::size_t n = 0; n + 1 < good.size(); n += 5) {
        CHECK_FALSE(CommandLog::deserialize(std::span<const std::uint8_t>(good.data(), n)).has_value());
    }
    CHECK_FALSE(CommandLog::deserialize({}).has_value());
}

TEST_CASE("command log: wrong magic or version is reported with a clear error") {
    // Rebuild a stream with a valid checksum but wrong header fields.
    auto with_header = [](std::uint8_t magic0, std::uint16_t version) {
        ByteWriter w;
        w.u8(magic0);
        w.u8('C');
        w.u8('L');
        w.u8('1');
        w.u16(version);
        w.u32(0);
        pat::core::HashStream h;
        h.bytes(w.data());
        w.u64(h.value());
        return w.take();
    };
    const auto bad_magic = CommandLog::deserialize(with_header('X', CommandLog::kFormatVersion));
    REQUIRE_FALSE(bad_magic.has_value());
    CHECK(bad_magic.error().message.find("magic") != std::string::npos);

    const auto bad_version = CommandLog::deserialize(with_header('P', 999));
    REQUIRE_FALSE(bad_version.has_value());
    CHECK(bad_version.error().message.find("version") != std::string::npos);
}
