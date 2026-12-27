#pragma once

// Shared world checks for tests (header-only).

#include "pat/sim/economy/invariants.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <string_view>

namespace pat::test {

/// Fails the test (printing every problem) unless the world passes check_invariants().
inline void require_valid(const sim::World& world) {
    const auto problems = world.check_invariants();
    for (const auto& problem : problems) {
        MESSAGE(problem);
    }
    REQUIRE(problems.empty());
}

/// require_valid(world) plus the economy rule invariants (check_rules_invariants) under `rules`.
inline void require_valid(const sim::World& world, const sim::economy::EconomyRules& rules) {
    require_valid(world);
    const auto broken = sim::economy::check_rules_invariants(world, rules);
    for (const auto& problem : broken) {
        MESSAGE(problem);
    }
    REQUIRE(broken.empty());
}

/// Makes `player` the house of the player (E30-T03: GameSetup is the one source of "who plays"): a running
/// game of the requested scenario that starts today with the primary goal `goal`. Needs dynasty mode.
inline void start_game(sim::World& world,
                       sim::DynastyId player,
                       sim::game::Goal goal = sim::game::Goal::Survive,
                       std::string_view scenario = "m1") {
    sim::game::Setup setup;
    setup.scenario_key = scenario;
    setup.start_date = world.today();
    setup.player = player;
    REQUIRE(world.create_game(setup, goal));
}

}  // namespace pat::test
