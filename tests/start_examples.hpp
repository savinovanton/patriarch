#pragma once

#include "pat/content/campaign.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>

namespace pat::test::opening {

inline constexpr std::uint64_t kSeed = 7;
inline constexpr std::array<std::string_view, 4> kStarts{"golitsyn", "sheremetev", "menshikov", "family"};

inline content::CampaignChoice choice(std::string_view key) {
    content::CampaignChoice start;
    start.goal = "survive";
    if (key == "family") {
        auto& founder = start.founder.emplace();
        founder.custom.surname = "Соколин";
        founder.custom.house_genitive = "Соколиных";
        founder.name = "ivan";
        founder.father = "petr";
        founder.province = "ru_tver";
        founder.family = 1;
    } else {
        start.house = key;
    }
    return start;
}

struct Expected {
    std::string opening;
    std::string anniversary;
};

/// Both the menu and the portable simulator read these expectations. No simulation
/// path, including the CLI, is used as the other's expected value at test time.
inline Expected expected(std::string_view key) {
    std::ifstream input(std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "start_m1_golden.txt");
    REQUIRE(input.good());
    Expected result;
    for (const auto name : kStarts) {
        std::string id;
        Expected row;
        REQUIRE(static_cast<bool>(input >> id >> row.opening >> row.anniversary));
        REQUIRE(id == name);
        if (name == key)
            result = row;
    }
    std::string extra;
    REQUIRE_FALSE(static_cast<bool>(input >> extra));
    REQUIRE(result.opening.size() == 16);
    REQUIRE(result.anniversary.size() == 16);
    return result;
}

inline void check_first_day(const sim::Simulation& run, const Expected& hashes) {
    const auto& world = run.world();
    CHECK(world.today() == sim::Date::from_ymd(1703, 1, 1));
    CHECK(run.tick_count() == 1);
    CHECK(world.game().setup.status == sim::game::GameStatus::Running);
    REQUIRE(world.exists(sim::game::player_dynasty(world)));
    const auto* primary = world.find_goal(sim::game::kPrimarySlot);
    REQUIRE(primary);
    CHECK(primary->goal == sim::game::Goal::Survive);
    CHECK_FALSE(world.find_goal(sim::game::kSecondarySlot));
    CHECK(std::format("{:016x}", world.compute_hash().total) == hashes.opening);
}
}  // namespace pat::test::opening
