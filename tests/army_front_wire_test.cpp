#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <limits>
#include <span>
#include <vector>

using namespace pat::sim;

namespace {
cmd::SetFrontState front_step() {
    return {army::kNorthFront,
            cmd::FrontStep::Monthly,
            army::FrontState::War,
            cmd::FrontReason::Threshold,
            8193,
            4101,
            2367,
            103,
            -1};
}

bool reads(const Command& command) {
    pat::core::ByteWriter out;
    write_command(out, command);
    pat::core::ByteReader input(out.data());
    Command decoded;
    return read_command(input, decoded) && input.at_end() && decoded == command;
}
}  // namespace

TEST_SUITE("army front wire") {
    TEST_CASE("front commands roundtrip through wire, log and pending save") {
        const Date date = Date::from_ymd(1703, 7, 1);
        const std::vector<Command> commands{{DynastyId(2), cmd::AssignToFront{17, army::kNorthFront}},
                                            {DynastyId(2), cmd::RecallFromFront{17, cmd::FrontRecall::Owner}},
                                            {{}, cmd::RecallFromFront{17, cmd::FrontRecall::Peace}},
                                            {{}, front_step()}};
        const std::uint16_t tags[] = {183, 184, 184, 189};
        const std::string_view names[] = {
            "AssignToFront", "RecallFromFront", "RecallFromFront", "SetFrontState"};
        CommandLog log;
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto& command = commands[i];
            CHECK(static_cast<std::uint16_t>(type_of(command)) == tags[i]);
            CHECK(to_string(type_of(command)) == names[i]);
            CHECK(reads(command));
            pat::core::ByteWriter out;
            write_command(out, command);
            for (std::size_t n = 0; n < out.size(); ++n) {
                pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(n));
                Command decoded;
                CHECK_FALSE(read_command(truncated, decoded));
            }
            log.append(
                {date, i < 2 ? CommandSource::External : CommandSource::Internal, Rejection::None, command});
        }
        const auto decoded_log = CommandLog::deserialize(log.serialize());
        REQUIRE(decoded_log);
        CHECK(decoded_log.value() == log);
        World world(date, 7);
        const auto saved = deserialize_save(serialize_save(world, commands));
        REQUIRE(saved);
        CHECK(saved.value().pending_internal == commands);
    }

    TEST_CASE("front state wire preserves field widths, signed deltas and enum endpoints") {
        auto step = front_step();
        step.kind = cmd::FrontStep::Adjust;
        step.state = army::FrontState::Truce;
        step.reason = cmd::FrontReason::Scenario;
        step.pressure = std::numeric_limits<std::int32_t>::min();
        step.enemy = std::numeric_limits<std::int32_t>::max();
        step.fatigue = -17;
        step.losses = std::numeric_limits<std::uint32_t>::max();
        pat::core::ByteWriter expected;
        write_command_tag(expected, 189);
        expected.u32(DynastyId{}.value());
        expected.u8(army::kNorthFront);
        expected.u8(3);
        expected.u8(4);
        expected.u16(3);
        expected.i32(std::numeric_limits<std::int32_t>::min());
        expected.i32(std::numeric_limits<std::int32_t>::max());
        expected.i32(-17);
        expected.u32(std::numeric_limits<std::uint32_t>::max());
        expected.u8(255);
        pat::core::ByteWriter encoded;
        write_command(encoded, {{}, step});
        CHECK(encoded.data() == expected.data());
        CHECK(reads({{}, step}));
        for (const auto kind : {cmd::FrontStep::State, cmd::FrontStep::Monthly, cmd::FrontStep::Adjust}) {
            for (const auto state : {army::FrontState::Peace,
                                     army::FrontState::Tension,
                                     army::FrontState::War,
                                     army::FrontState::Truce}) {
                for (const auto reason : {cmd::FrontReason::Project,
                                          cmd::FrontReason::Event,
                                          cmd::FrontReason::Scenario,
                                          cmd::FrontReason::Threshold}) {
                    for (const auto crossed : {-1, 0, 1}) {
                        step.kind = kind;
                        step.state = state;
                        step.reason = reason;
                        step.crossed = static_cast<std::int8_t>(crossed);
                        CHECK(reads({{}, step}));
                    }
                }
            }
        }
    }

    TEST_CASE("front wire rejects malformed enum and crossing values") {
        for (const auto reason : {0, 3, 255}) {
            CHECK_FALSE(reads({{}, cmd::RecallFromFront{17, static_cast<cmd::FrontRecall>(reason)}}));
        }
        for (const auto invalid : {0, 4, 255}) {
            auto step = front_step();
            step.kind = static_cast<cmd::FrontStep>(invalid);
            CHECK_FALSE(reads({{}, step}));
        }
        for (const auto invalid : {0, 5, 255}) {
            auto step = front_step();
            step.state = static_cast<army::FrontState>(invalid);
            CHECK_FALSE(reads({{}, step}));
        }
        for (const auto invalid : {0, 5, 256, 65535}) {
            auto step = front_step();
            step.reason = static_cast<cmd::FrontReason>(invalid);
            CHECK_FALSE(reads({{}, step}));
        }
        for (const auto invalid : {-128, -2, 2, 127}) {
            auto step = front_step();
            step.crossed = static_cast<std::int8_t>(invalid);
            CHECK_FALSE(reads({{}, step}));
        }
    }

    TEST_CASE("system state and peace recalls require internal source and system actor") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        const std::vector<Command> commands{{{}, front_step()},
                                            {{}, cmd::RecallFromFront{17, cmd::FrontRecall::Peace}}};
        for (const auto& system : commands) {
            const Command house{DynastyId(0), system.payload};
            for (const auto& command : {system, house}) {
                const auto result = validate(world, command, {}, CommandSource::External);
                REQUIRE_FALSE(result);
                CHECK(result.error().reason == Rejection::NotAuthorized);
                CHECK(process_commands(world, {&command, 1}, CommandSource::External, log, {}).rejected == 1);
                CHECK(log.entries().back().outcome == Rejection::NotAuthorized);
            }
            const auto result = validate(world, house, {}, CommandSource::Internal);
            REQUIRE_FALSE(result);
            CHECK(result.error().reason == Rejection::NotAuthorized);
        }
    }
}
