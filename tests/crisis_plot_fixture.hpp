#pragma once

#include "pat/sim/command_log.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>
#include <memory>

namespace pat::test::crisis_plot {

using namespace sim;
using namespace sim::crisis;

inline constexpr auto kStart = Date::from_ymd(1703, 5, 20);
inline constexpr auto kAdultBirth = Date::from_ymd(1670, 1, 1);
inline constexpr std::uint64_t kSeed = 413;
inline constexpr DynastyId kCrown{0}, kOrganizer{1}, kAlly{2}, kPlayer{3};

struct Fixture {
    World world{kStart, kSeed};
    std::shared_ptr<CrisisRules> rules = std::make_shared<CrisisRules>(CrisisRules::defaults());
    std::shared_ptr<const CourtRules> court_rules =
        std::make_shared<const CourtRules>(CourtRules::defaults());
    CommandLog log;
    CharacterId candidate;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (const auto house : {kCrown, kOrganizer, kAlly, kPlayer}) {
            REQUIRE(world.create_dynasty(core::StringId(house.value() + 1U)) == house);
            const auto birth = house == kCrown ? Date::from_ymd(1650, 1, 1) : kAdultBirth;
            REQUIRE(world.set_dynasty_head(house, person(house, birth)));
        }
        candidate = person(kCrown, Date::from_ymd(1675, 1, 1), head(kCrown));
        REQUIRE(world.enable_economy(kCrown));

        Realm realm;
        realm.enabled = 1;
        realm.emperor = head(kCrown);
        realm.throne_house = realm.line_house = kCrown;
        realm.reign_start = kStart - 365;
        realm.stability_x100 = 7500;
        REQUIRE(world.set_crisis_realm(realm));
        REQUIRE(world.set_crisis_claim({candidate, kCrown, ClaimBasis::Blood, kStart}));
    }

    [[nodiscard]] CharacterId person(DynastyId house, Date birth = kAdultBirth, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = birth;
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    [[nodiscard]] CharacterId head(DynastyId house) const { return world.dynasties().head[house.index()]; }

    [[nodiscard]] CommandContent content() const {
        return {.court = court_rules.get(), .crisis = rules.get()};
    }

    ApplyStats execute(std::initializer_list<Command> commands) {
        return process_commands(
            world, {commands.begin(), commands.size()}, CommandSource::External, log, content());
    }

    [[nodiscard]] Command start_order() const {
        return {kOrganizer,
                cmd::StartPlot{PlotKind::ChangeSovereign, candidate, head(kCrown), head(kOrganizer)}};
    }

    [[nodiscard]] PlotId start() {
        const auto expected = world.crisis().realm.next_plot_id;
        REQUIRE(execute({start_order()}).applied == 1);
        REQUIRE(world.find_crisis_plot(expected) != nullptr);
        return expected;
    }

    [[nodiscard]] Simulation simulation() const {
        Simulation result(world);
        result.set_crisis_content(rules);
        result.set_court_content(court_rules);
        result.add_system(make_plot_system(rules));
        return result;
    }
};

}  // namespace pat::test::crisis_plot
