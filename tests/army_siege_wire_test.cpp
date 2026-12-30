#include "pat/sim/army/commands.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <span>
#include <vector>

using namespace pat::sim;

namespace {
cmd::AdvanceSiege siege_step(std::size_t count = 2) {
    cmd::AdvanceSiege step;
    step.siege = 7;
    step.province = ProvinceId(3);
    step.step = cmd::SiegeStep::Assault;
    step.progress_pm = 731;
    step.wall_pm = 407;
    step.stores_days = 39;
    step.stage = army::SiegeStage::Breached;
    step.garrison_loss = 123;
    step.end_kind = cmd::SiegeEnd::Assault;
    for (std::size_t i = 0; i < count; ++i) {
        cmd::SiegeLoss entry;
        entry.army = 100 + static_cast<std::uint32_t>(i);
        for (std::size_t branch = 0; branch < entry.loss.size(); ++branch)
            entry.loss[branch] = 10 + static_cast<std::uint32_t>(i + branch);
        step.losses.push_back(entry);
    }
    return step;
}

bool reads(const Command& command) {
    pat::core::ByteWriter out;
    write_command(out, command);
    pat::core::ByteReader input(out.data());
    Command decoded;
    return read_command(input, decoded) && input.at_end() && decoded == command;
}
}  // namespace

TEST_SUITE("army siege wire") {
    TEST_CASE("siege commands roundtrip through wire, log and pending save") {
        const Date date = Date::from_ymd(1703, 7, 1);
        const std::vector<Command> commands{
            {DynastyId(2), cmd::OrderSiege{17, ProvinceId(3), 2}},
            {{}, cmd::SetFortress{ProvinceId(3), 4, army::FortHolder::Rebels, 987, 77, 631, cmd::kFortAll}},
            {{}, siege_step()}};
        const std::uint16_t tags[] = {182, 191, 187};
        const std::string_view names[] = {"OrderSiege", "SetFortress", "AdvanceSiege"};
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
                {date, i == 0 ? CommandSource::External : CommandSource::Internal, Rejection::None, command});
        }
        const auto decoded_log = CommandLog::deserialize(log.serialize());
        REQUIRE(decoded_log);
        CHECK(decoded_log.value() == log);
        World world(date, 7);
        const auto saved = deserialize_save(serialize_save(world, commands));
        REQUIRE(saved);
        CHECK(saved.value().pending_internal == commands);
        CHECK(reads({{}, siege_step(0)}));
        CHECK(reads({{}, siege_step(army::kMaxArmies)}));
    }

    TEST_CASE("siege loss counts and enum ranges reject malformed wire") {
        CHECK_FALSE(reads({{}, siege_step(army::kMaxArmies + 1)}));
        for (const auto invalid : {0, 1, 2, 3}) {
            auto step = siege_step();
            if (invalid == 0)
                step.step = static_cast<cmd::SiegeStep>(0);
            else if (invalid == 1)
                step.step = static_cast<cmd::SiegeStep>(255);
            else if (invalid == 2)
                step.stage = static_cast<army::SiegeStage>(255);
            else
                step.end_kind = static_cast<cmd::SiegeEnd>(255);
            CHECK_FALSE(reads({{}, step}));
        }
        cmd::SetFortress fort;
        fort.holder = static_cast<army::FortHolder>(255);
        CHECK_FALSE(reads({{}, fort}));

        // A forged u16 count must fail before allocating/reading any loss records.
        pat::core::ByteWriter out;
        write_command_tag(out, 187);
        out.u32(DynastyId{}.value());
        out.u32(7);
        out.u32(3);
        out.u8(static_cast<std::uint8_t>(cmd::SiegeStep::Weekly));
        out.u16(0);
        out.u16(army::kMaxWallPm);
        out.u16(0);
        out.u8(static_cast<std::uint8_t>(army::SiegeStage::Investing));
        out.u32(0);
        out.u8(static_cast<std::uint8_t>(cmd::SiegeEnd::None));
        out.u16(UINT16_MAX);
        pat::core::ByteReader input(out.data());
        Command decoded;
        CHECK_FALSE(read_command(input, decoded));
    }

    TEST_CASE("siege system commands require an internal source and a system actor") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        for (const auto& system : std::vector<Command>{{{}, siege_step()}, {{}, cmd::SetFortress{}}}) {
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
        const Command system_order{{}, cmd::OrderSiege{}};
        const auto result = validate(world, system_order, {}, CommandSource::External);
        REQUIRE_FALSE(result);
        CHECK(result.error().reason == Rejection::NotAuthorized);
    }
}
