#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <span>
#include <vector>

using namespace pat::sim;

TEST_SUITE("army attrition log") {
    TEST_CASE("attrition wire, log and pending save preserve all eight entries") {
        const Date date = Date::from_ymd(1703, 7, 1);
        cmd::ApplyArmyAttrition attrition;
        attrition.province = ProvinceId(3);
        for (std::uint32_t i = 0; i < cmd::kMaxAttritionEntries; ++i) {
            cmd::AttritionEntry entry;
            entry.army = 100 + i;
            for (std::size_t branch = 0; branch < entry.loss.size(); ++branch)
                entry.loss[branch] = 10 + i + static_cast<std::uint32_t>(branch);
            entry.morale_delta = -100 - static_cast<std::int32_t>(i);
            entry.supply_x100 = 7000 + static_cast<std::int32_t>(i);
            entry.flags_set = 1;
            entry.flags_clear = 2;
            entry.arrears = static_cast<std::uint8_t>(3 + i);
            attrition.entries.push_back(entry);
        }
        std::vector<Command> commands;
        CommandLog log;
        for (const auto reason : {cmd::AttritionReason::Supply,
                                  cmd::AttritionReason::Pay,
                                  cmd::AttritionReason::Front,
                                  cmd::AttritionReason::Event,
                                  cmd::AttritionReason::Coup}) {
            attrition.reason = reason;
            commands.push_back({{}, attrition});
            const auto& command = commands.back();
            CHECK(static_cast<std::uint16_t>(type_of(command)) == 190);
            CHECK(to_string(type_of(command)) == "ApplyArmyAttrition");
            pat::core::ByteWriter out;
            write_command(out, command);
            pat::core::ByteReader input(out.data());
            Command decoded;
            REQUIRE(read_command(input, decoded));
            CHECK(decoded == command);
            CHECK(input.at_end());
            for (std::size_t n = 0; n < out.data().size(); ++n) {
                pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(n));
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

        attrition.entries.push_back({});
        const Command oversized{{}, attrition};
        pat::core::ByteWriter out;
        write_command(out, oversized);
        pat::core::ByteReader input(out.data());
        Command decoded;
        CHECK_FALSE(read_command(input, decoded));
    }

    TEST_CASE("attrition requires an internal source and a system actor") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        const auto hash = world.compute_hash();
        CommandLog log;
        const Command system{{}, cmd::ApplyArmyAttrition{ProvinceId(0), cmd::AttritionReason::Supply, {}}};
        const Command house{DynastyId(0), system.payload};
        for (const auto& command : {system, house}) {
            CHECK(process_commands(world, {&command, 1}, CommandSource::External, log, {}).rejected == 1);
            CHECK(world.compute_hash() == hash);
            CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
        }
        CHECK(process_commands(world, {&house, 1}, CommandSource::Internal, log, {}).rejected == 1);
        CHECK(world.compute_hash() == hash);
        CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
    }
}
