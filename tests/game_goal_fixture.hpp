#pragma once

#include "pat/sim/game/goal_system.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <memory>
#include <utility>

#include "world_fixture.hpp"

namespace pat::test::campaign {

using namespace sim;
using namespace sim::game;

inline constexpr DynastyId kRival(0);
inline constexpr DynastyId kPlayer(1);
inline constexpr Date kDayBefore = Date::from_ymd(1722, 12, 31);
inline constexpr Date kDeadline = Date::from_ymd(1723, 1, 1);
inline constexpr std::uint64_t kSeed = 7;

inline World goal_world(Goal primary, Date start = kDayBefore) {
    World world(start, kSeed);
    REQUIRE(world.enable_dynasty_mode());
    for (const auto house : {kRival, kPlayer}) {
        REQUIRE(world.create_dynasty(pat::core::StringId(house.value() + 1)) == house);
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = Date::from_ymd(start.year() - 47, 1, 1);
        const auto head = world.create_character(init);
        REQUIRE(head.valid());
        REQUIRE(world.set_dynasty_head(house, head));
    }

    auto realm = world.crisis().realm;
    realm.enabled = 1;
    realm.emperor = world.dynasties().head[kRival.index()];
    realm.throne_house = kRival;
    realm.line_house = kRival;
    realm.reign_start = Date::from_ymd(1703, 1, 1);
    realm.phase = realm.max_phase = 1;
    realm.phase_since = realm.reign_start;
    realm.stability_x100 = 5500;
    REQUIRE(world.set_crisis_realm(realm));
    pat::test::start_game(world, kPlayer, primary);
    return world;
}

inline Simulation goal_simulation(World world, const GameRules& rules = {}) {
    SimulationConfig config;
    config.game_rules = std::make_shared<const GameRules>(rules);
    config.goals_enabled = true;
    return Simulation(std::move(world), std::move(config));
}

inline Simulation campaign_simulation(World world, const GameRules& rules = {}) {
    auto simulation = goal_simulation(std::move(world), rules);
    simulation.add_system(make_goals_system());
    simulation.add_system(make_game_end_system());
    return simulation;
}

}  // namespace pat::test::campaign
