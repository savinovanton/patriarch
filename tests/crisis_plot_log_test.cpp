#include "pat/sim/command_log.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace pat::sim;

namespace {

constexpr auto kToday = Date::from_ymd(1703, 5, 20);
constexpr crisis::PlotId kPlot = 0x01020304U;
constexpr DynastyId kHouse{2};
constexpr CharacterId kMember{7};

}  // namespace

TEST_CASE("plot command log: stable tags and payload bytes") {
    const std::array<Command, 5> commands{{
        {kHouse, cmd::StartPlot{crisis::PlotKind::ChangeSovereign, kMember, CharacterId{8}, CharacterId{9}}},
        {kHouse, cmd::JoinPlot{kPlot, DynastyId{3}, kMember, cmd::JoinPlot::kInvite}},
        {kHouse, cmd::LeavePlot{kPlot, kMember, cmd::LeavePlot::kVoluntary}},
        {kHouse, cmd::ContributeToPlot{kPlot, kMember, crisis::Contribution::Forces, 0x0102, 0}},
        {{}, cmd::AdvancePlot{kPlot, cmd::AdvancePlot::kReady, 10000, 0x1234, 0x0102, 1}},
    }};
    const std::array<std::string_view, 5> names{
        "StartPlot", "JoinPlot", "LeavePlot", "ContributeToPlot", "AdvancePlot"};
    const std::array<std::vector<std::uint8_t>, 5> bytes{{
        {0x98, 1, 2, 0, 0, 0, 1, 7, 0, 0, 0, 8, 0, 0, 0, 9, 0, 0, 0},
        {0x99, 1, 2, 0, 0, 0, 4, 3, 2, 1, 3, 0, 0, 0, 7, 0, 0, 0, 1},
        {0x9A, 1, 2, 0, 0, 0, 4, 3, 2, 1, 7, 0, 0, 0, 1},
        {0x9B, 1, 2, 0, 0, 0, 4, 3, 2, 1, 7, 0, 0, 0, 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xA1, 1, 0xFF, 0xFF, 0xFF, 0xFF, 4, 3, 2, 1, 4, 0x10, 0x27, 0, 0, 0x34, 0x12, 0, 0, 2, 1, 0, 0, 1},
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

        auto truncated = bytes[i];
        truncated.pop_back();
        pat::core::ByteReader short_reader(truncated);
        CHECK_FALSE(read_command(short_reader, decoded));
    }
}

TEST_CASE("plot command log: rejected arguments stay readable and are excluded from replay input") {
    const Command accepted{kHouse,
                           cmd::ContributeToPlot{kPlot, kMember, crisis::Contribution::Money, 2, 4000}};
    CommandLog log;
    log.append({kToday, CommandSource::External, Rejection::None, accepted});
    log.append({kToday,
                CommandSource::Internal,
                Rejection::None,
                {{}, cmd::AdvancePlot{kPlot, cmd::AdvancePlot::kWeekly, 55, 22, 900, 0}}});
    const std::array<CommandPayload, 5> invalid{
        cmd::StartPlot{static_cast<crisis::PlotKind>(255), {}, {}, {}},
        cmd::JoinPlot{kPlot, {}, {}, 255},
        cmd::LeavePlot{kPlot, kMember, 255},
        cmd::ContributeToPlot{kPlot, kMember, static_cast<crisis::Contribution>(255), -7, -123456789012LL},
        cmd::AdvancePlot{kPlot, 255, -1700, -2500, -900, 255},
    };
    for (const auto& payload : invalid) {
        log.append({kToday, CommandSource::External, Rejection::InvalidArgument, {kHouse, payload}});
    }
    const auto decoded = CommandLog::deserialize(log.serialize());
    REQUIRE(decoded.has_value());
    CHECK(decoded.value() == log);
    const std::vector<Command> replay_input{accepted};
    CHECK(decoded.value().external_commands_on(kToday) == replay_input);
}

TEST_CASE("plot commands: external input cannot impersonate the system") {
    World world(kToday, 3);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(pat::core::StringId{1});
    REQUIRE(house.valid());
    const std::array<CommandPayload, 4> system_only{
        cmd::AdvancePlot{kPlot, cmd::AdvancePlot::kWeekly, 10, 50, 100, 0},
        cmd::LeavePlot{kPlot, kMember, cmd::LeavePlot::kDied},
        cmd::LeavePlot{kPlot, kMember, cmd::LeavePlot::kIneligible},
        cmd::LeavePlot{kPlot, kMember, cmd::LeavePlot::kClosed},
    };
    const CommandContent content;
    CommandLog log;
    for (const auto& payload : system_only) {
        const std::array<Command, 2> external{{{{}, payload}, {house, payload}}};
        for (const auto& command : external) {
            const auto checked = validate(world, command, content, CommandSource::External);
            REQUIRE_FALSE(checked.has_value());
            CHECK(checked.error().reason == Rejection::NotAuthorized);
        }
        const auto checked = validate(world, external.back(), content, CommandSource::Internal);
        REQUIRE_FALSE(checked.has_value());
        CHECK(checked.error().reason == Rejection::NotAuthorized);

        const auto stats = process_commands(world, external, CommandSource::External, log, content);
        CHECK(stats.applied == 0);
        CHECK(stats.rejected == external.size());
    }
    REQUIRE(log.entries().size() == 2 * system_only.size());
    for (const auto& entry : log.entries()) {
        CHECK(entry.outcome == Rejection::NotAuthorized);
    }
}

TEST_CASE("plot commands: system updates still apply after the player's game ends") {
    World world(kToday, 3);
    REQUIRE(world.enable_dynasty_mode());
    const auto crown = world.create_dynasty(pat::core::StringId{1});
    const auto player = world.create_dynasty(pat::core::StringId{2});
    const auto person = [&](DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(1670, 1, 1);
        return world.create_character(init);
    };
    const auto emperor = person(crown);
    const auto organizer = person(player);
    REQUIRE(world.set_dynasty_head(crown, emperor));
    REQUIRE(world.set_dynasty_head(player, organizer));

    crisis::Realm realm;
    realm.enabled = 1;
    realm.emperor = emperor;
    realm.line_house = realm.throne_house = crown;
    realm.reign_start = kToday - 365;
    REQUIRE(world.set_crisis_realm(realm));
    crisis::Plot row;
    row.organizer = player;
    row.organizer_char = row.candidate = organizer;
    row.target = emperor;
    row.created = kToday;
    row.secrecy_x100 = 6700;
    const auto plot = world.add_crisis_plot(row);
    REQUIRE(plot.has_value());

    game::Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = kToday;
    setup.player = player;
    REQUIRE(world.create_game(setup, game::Goal::Survive));
    REQUIRE(world.end_game(game::GameStatus::Won, game::EndReason::GoalReached, kToday));

    const auto rules = crisis::CrisisRules::defaults();
    const CommandContent content{.crisis = &rules};
    const Command update{{}, cmd::AdvancePlot{*plot, cmd::AdvancePlot::kWeekly, 50, 6700, 100, 0}};
    CommandLog log;
    const auto stats = process_commands(world, {&update, 1}, CommandSource::Internal, log, content);
    REQUIRE(stats.applied == 1);
    REQUIRE(world.find_crisis_plot(*plot) != nullptr);
    CHECK(world.find_crisis_plot(*plot)->readiness_x100 == 50);
    CHECK(log.external_commands_on(kToday).empty());
}
