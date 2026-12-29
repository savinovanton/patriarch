#pragma once

#include "pat/sim/marriage_rules.hpp"
#include "pat/sim/simulation.hpp"

#include <memory>

#include "marriage_test_fixture.hpp"

namespace pat::test::marriage {
struct MatchmakerScene : Scene {
    MarriageRules rules = MarriageRules::defaults();

    explicit MatchmakerScene(Date today = Date::from_ymd(1703, 4, 30)) : Scene(today) {
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        REQUIRE(world.set_dynasty_head(bride_house, bride));
        rules.score = {.honor_weight_permille = 1000, .honor_gap_limit = 100, .accept_threshold = -100};
    }

    void set_player(DynastyId house) {
        game::Setup setup;
        setup.scenario_key = "m1";
        setup.start_date = world.today();
        setup.player = house;
        REQUIRE(world.create_game(setup, game::Goal::Survive));
        rules.matchmaker.ai_may_propose_to_player = true;
    }

    [[nodiscard]] SimulationConfig config() const {
        return {.marriage_rules = std::make_shared<MarriageRules>(rules)};
    }
};
}  // namespace pat::test::marriage
