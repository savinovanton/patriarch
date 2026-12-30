#include "pat/sim/command_changes.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <memory>
#include <vector>

using namespace pat::sim;
using namespace pat::sim::army;
using namespace pat::sim::events;

namespace {
Command front_command(cmd::FrontStep kind, FrontState state = FrontState::Peace, std::int8_t crossed = 0) {
    cmd::SetFrontState command;
    command.kind = kind;
    command.state = state;
    command.crossed = crossed;
    return {{}, command};
}

std::vector<Occurrence>
collect(World& world, const CommandLog& log, std::span<const FrontStateChange> changes = {}) {
    Dispatcher dispatcher(std::make_shared<EventSet>(), Catalog::engine());
    dispatcher.begin(world);
    dispatcher.collect_occurrences(world, log.entries(), {}, {}, {}, {}, {}, {}, {}, {}, {}, changes);
    std::vector<Occurrence> result;
    for (const auto& occurrence : dispatcher.occurrences())
        if (occurrence.action == action::kFrontStateChanged || occurrence.action == action::kFrontThreshold)
            result.push_back(occurrence);
    return result;
}

void append(CommandLog& log, const World& world, Command command, Rejection outcome = Rejection::None) {
    log.append({world.today(), CommandSource::Internal, outcome, command});
}

void check_realm(const Occurrence& occurrence) {
    CHECK(occurrence.root_count == 1);
    CHECK(occurrence.roots[0] == Scope::make(ScopeKind::Realm, 0));
    for (const auto scope : occurrence.provided)
        CHECK(scope == Scope{});
    CHECK(occurrence.param2 == 0);
}
}  // namespace

TEST_SUITE("army front events") {
    TEST_CASE("front action script metadata exposes only the realm root") {
        const auto catalog = Catalog::engine();
        const std::array names{"on_front_state_changed", "on_front_threshold"};
        const std::array<std::uint16_t, 2> codes{132, 133};
        CHECK(action::kFrontStateChanged == codes[0]);
        CHECK(action::kFrontThreshold == codes[1]);
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto* entry = catalog.find_on_action(names[i]);
            REQUIRE(entry);
            CHECK(entry->code == codes[i]);
            CHECK(catalog.find_on_action_code(codes[i]) == entry);
            REQUIRE(entry->roles.size() == 1);
            CHECK(entry->roles[0].name == "realm");
            CHECK(entry->roles[0].kind == ScopeKind::Realm);
            CHECK(entry->provides.empty());
            CHECK(entry->pulse == PulseKind::None);
            CHECK_FALSE(entry->reserved);
            CHECK_FALSE(entry->dormant);
        }
        REQUIRE(catalog.find_on_action("on_siege_end"));
        CHECK(catalog.find_on_action("on_siege_end")->code == 131);
        REQUIRE(catalog.find_on_action("on_rebels_defeated"));
        CHECK(catalog.find_on_action("on_rebels_defeated")->code == 138);
    }

    TEST_CASE("state actions preserve each captured previous state at its command boundary") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::Truce));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::Peace));
        const std::array changes{FrontStateChange{0, 2}, FrontStateChange{1, 3}, FrontStateChange{2, 4}};
        const auto occurrences = collect(world, log, changes);
        REQUIRE(occurrences.size() == 3);
        const std::array params{3 + 256 * 2, 4 + 256 * 3, 1 + 256 * 4};
        for (std::size_t i = 0; i < occurrences.size(); ++i) {
            CHECK(occurrences[i].action == action::kFrontStateChanged);
            CHECK(occurrences[i].param == params[i]);
            check_realm(occurrences[i]);
        }
        CHECK(collect(world, log).empty());
    }

    TEST_CASE("rejected mismatched missing and invalid state captures do not hide later changes") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War), Rejection::InvalidState);
        append(log, world, front_command(cmd::FrontStep::Monthly));
        append(log, world, front_command(cmd::FrontStep::Adjust));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::Truce));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::None));
        append(log, world, front_command(cmd::FrontStep::State, static_cast<FrontState>(255)));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::Peace));
        const std::array changes{FrontStateChange{0, 1},
                                 FrontStateChange{1, 1},
                                 FrontStateChange{2, 1},
                                 FrontStateChange{4, 2},
                                 FrontStateChange{5, 0},
                                 FrontStateChange{6, 5},
                                 FrontStateChange{7, 3},
                                 FrontStateChange{8, 1},
                                 FrontStateChange{9, 1},
                                 FrontStateChange{10, 4},
                                 FrontStateChange{99, 1}};
        const auto occurrences = collect(world, log, changes);
        REQUIRE(occurrences.size() == 2);
        CHECK(occurrences[0].param == 3 + 256 * 2);
        CHECK(occurrences[1].param == 1 + 256 * 4);
        for (const auto& occurrence : occurrences)
            CHECK(occurrence.action == action::kFrontStateChanged);
    }

    TEST_CASE("threshold actions carry signed monthly crossings only for accepted commands") {
        World world(Date::from_ymd(1703, 7, 1), 7);
        CommandLog log;
        for (const auto crossed : {-1, 1, 0, -2, 2})
            append(
                log,
                world,
                front_command(cmd::FrontStep::Monthly, FrontState::War, static_cast<std::int8_t>(crossed)));
        append(log, world, front_command(cmd::FrontStep::State, FrontState::War, 1));
        append(log, world, front_command(cmd::FrontStep::Adjust, FrontState::War, -1));
        append(log,
               world,
               front_command(cmd::FrontStep::Monthly, FrontState::War, 1),
               Rejection::InvalidArgument);
        const auto occurrences = collect(world, log);
        REQUIRE(occurrences.size() == 2);
        CHECK(occurrences[0].param == -1);
        CHECK(occurrences[1].param == 1);
        for (const auto& occurrence : occurrences) {
            CHECK(occurrence.action == action::kFrontThreshold);
            check_realm(occurrence);
        }
    }
}
