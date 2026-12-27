#include "pat/core/string_interner.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

using namespace pat::sim;

namespace {

constexpr auto kToday = Date::from_ymd(1703, 5, 2);

}  // namespace

TEST_CASE("emperor agenda command log: stable tag and little-endian payload") {
    cmd::SetEmperorAgenda agenda;
    agenda.slots = {{{crisis::ProjectKind::War, 1, 0x0102},
                     {crisis::ProjectKind::Taxes, -2, 0x0304},
                     {crisis::ProjectKind::Purges, 3, 0x0506}}};
    agenda.noise_pm = -7;
    agenda.purge_target = DynastyId{0x01020304U};
    const Command command{{}, agenda};
    CHECK(static_cast<std::uint16_t>(type_of(command)) == 146);
    CHECK(to_string(type_of(command)) == "SetEmperorAgenda");

    const std::vector<std::uint8_t> bytes{
        0x92, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x01, 0x02, 0x01, 0x00, 0x00, 0x02, 0xFE, 0x04,
        0x03, 0x00, 0x00, 0x03, 0x03, 0x06, 0x05, 0x00, 0x00, 0xF9, 0xFF, 0x04, 0x03, 0x02, 0x01,
    };
    pat::core::ByteWriter writer;
    write_command(writer, command);
    CHECK(writer.data() == bytes);

    pat::core::ByteReader reader(bytes);
    Command decoded;
    REQUIRE(read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == command);

    const auto full = std::span<const std::uint8_t>(bytes);
    for (std::size_t size = 0; size < full.size(); ++size) {
        CAPTURE(size);
        pat::core::ByteReader truncated(full.first(size));
        CHECK_FALSE(read_command(truncated, decoded));
    }
}

TEST_CASE("emperor agenda command log: rejected arguments remain readable without entering replay") {
    const Command accepted{{}, cmd::SetEmperorAgenda{}};
    cmd::SetEmperorAgenda rejected;
    rejected.slots[0] = {static_cast<crisis::ProjectKind>(255),
                         std::numeric_limits<std::int8_t>::min(),
                         std::numeric_limits<std::int32_t>::min()};
    rejected.noise_pm = std::numeric_limits<std::int16_t>::min();
    CommandLog log;
    log.append({kToday, CommandSource::Internal, Rejection::None, accepted});
    log.append({kToday, CommandSource::Internal, Rejection::InvalidArgument, {{}, rejected}});
    log.append({kToday, CommandSource::External, Rejection::NotAuthorized, {DynastyId{2}, rejected}});

    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    CHECK(decoded.value().external_commands_on(kToday).empty());
}

TEST_CASE("emperor agenda command: an external sender cannot impersonate the system") {
    World world(kToday, 3);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId{1});
    REQUIRE(house.valid());
    const cmd::SetEmperorAgenda agenda;
    const std::array<Command, 2> external{{{{}, agenda}, {house, agenda}}};
    const auto before = world.compute_hash();
    CommandLog log;
    const auto stats = process_commands(world, external, CommandSource::External, log);
    CHECK(stats.applied == 0);
    CHECK(stats.rejected == external.size());
    REQUIRE(log.entries().size() == external.size());
    for (const auto& entry : log.entries()) {
        CHECK(entry.outcome == Rejection::NotAuthorized);
    }
    CHECK(world.compute_hash() == before);
}
