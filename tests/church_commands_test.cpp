#include "pat/sim/command_log.hpp"
#include "pat/sim/date.hpp"
#include "pat/sim/religion/commands.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

using namespace pat::sim;
namespace rel = pat::sim::religion;

TEST_CASE("church commands: stable tags, complete monthly and delta payloads, and internal source") {
    cmd::AdjustChurchState next;
    next.authority_x100 = 6010;
    next.unity_x100 = 4510;
    next.dependence_x100 = 5510;
    next.agenda = 2;
    next.veto_heat_x100 = 20;
    next.ob_avg_pm = 80;
    next.council_form = 3;
    next.council_pressure_x100 = 3050;
    cmd::AdjustChurchState change;
    change.kind = change.kDelta;
    change.field = change.kDependence;
    change.delta_x100 = -1500;
    const std::array<Command, 4> commands{{{{}, cmd::SetChurchPolicy{2, 24, 1}},
                                           {{}, next},
                                           {{}, change},
                                           {{}, cmd::AdvanceChurchHead{2, 3, 2, 900, 899}}}};
    const std::array<std::uint16_t, 4> tags{218, 219, 219, 223};
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    CommandLog log;
    CHECK(process_commands(world, commands, CommandSource::Internal, log).rejected == commands.size());
    REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));
    const auto before = world.compute_hash();
    for (std::size_t i = 0; i < commands.size(); ++i) {
        CAPTURE(i);
        pat::core::ByteWriter writer;
        write_command(writer, commands[i]);
        CHECK(static_cast<std::uint16_t>(type_of(commands[i])) == tags[i]);
        pat::core::ByteReader reader(writer.data());
        Command decoded;
        REQUIRE(read_command(reader, decoded));
        REQUIRE(reader.at_end());
        CHECK(decoded == commands[i]);
        auto short_bytes = writer.data();
        short_bytes.pop_back();
        pat::core::ByteReader truncated(short_bytes);
        CHECK_FALSE(read_command(truncated, decoded));
    }
    REQUIRE(process_commands(world, commands, CommandSource::External, log).rejected == commands.size());
    for (const auto& entry : log.entries()) {
        if (entry.source == CommandSource::External)
            CHECK(entry.outcome == Rejection::NotAuthorized);
    }
    CHECK(world.compute_hash() == before);
    CHECK(process_commands(world, std::span(commands).first(3), CommandSource::Internal, log).applied == 3);
    const auto& church = world.religion().church;
    CHECK(church.authority_x100 == 6010);
    CHECK(church.dependence_x100 == 4010);
    CHECK(church.council_pressure_x100 == 3050);
    CHECK(church.council_form == rel::HeadForm::Synod);
    CHECK(world.religion().meta.ob_avg_pm == 80);
    CHECK(church.policy_locked_until == date_plus_months(world.today(), 24));
    CHECK(world.rng().size() == 0);
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    CHECK(log.external_commands_on(world.today()).empty());
}

TEST_CASE("church commands: invalid events are atomic, locks bind drift and scenario effects restart them") {
    World world(Date::from_ymd(1703, 1, 31), 7);
    REQUIRE(world.enable_dynasty_mode());
    REQUIRE(world.enable_religion(rel::ReligionRules::defaults()));
    CommandLog log;
    const auto send = [&](const Command& command) {
        return process_commands(world, std::span(&command, 1), CommandSource::Internal, log).applied == 1;
    };
    REQUIRE(send({{}, cmd::SetChurchPolicy{2, 24, 1}}));
    const auto before = world.compute_hash();
    CHECK_FALSE(send({{}, cmd::SetChurchPolicy{1, 24, 1}}));
    CHECK_FALSE(send({{}, cmd::SetChurchPolicy{3, 24, 8}}));
    CHECK_FALSE(send({{}, cmd::SetChurchPolicy{1, 0, 1}}));
    CHECK_FALSE(send({DynastyId(0), cmd::SetChurchPolicy{1, 24, 8}}));
    cmd::AdjustChurchState change;
    change.agenda = 1;
    change.ob_avg_pm = 1001;
    CHECK_FALSE(send({{}, change}));
    change = {};
    change.kind = change.kDelta;
    change.field = 0;
    CHECK_FALSE(send({{}, change}));
    CHECK(world.compute_hash() == before);
    (void)world.advance_day();
    REQUIRE(send({{}, cmd::SetChurchPolicy{0, 24, 8}}));
    CHECK(world.religion().church.policy == rel::ChurchPolicy::Tolerance);
    CHECK(world.religion().church.policy_locked_until == date_plus_months(world.today(), 24));
    change.field = change.kAuthority;
    change.delta_x100 = std::numeric_limits<std::int32_t>::max();
    REQUIRE(send({{}, change}));
    CHECK(world.religion().church.authority_x100 == 10000);
    change.delta_x100 = std::numeric_limits<std::int32_t>::min();
    REQUIRE(send({{}, change}));
    CHECK(world.religion().church.authority_x100 == 0);
}
