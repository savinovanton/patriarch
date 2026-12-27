#pragma once

#include "pat/data/content_loader.hpp"
#include "pat/data/content_source.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "court_fixture.hpp"

namespace pat::scenario_fixture {

inline constexpr auto kManifest = R"PD(format_version = 1
scenario "fixture" {
    name_key = "scen.fixture.name"
    desc_key = "scen.fixture.desc"
    start_date = 1703.01.01
    crown = dynasty:crown
    emperor = person:crown.peter
    playable = [ dynasty:house ]
    custom_house = yes
    foundable_provinces = [ province:estate ]
    goal_presets = [ goal:survive ]
    default_goal = goal:survive
    scored = [ dynasty:house ]
    includes = [ "goals.pd" "houses.pd" "holdings.pd" ]
}
)PD";

inline constexpr auto kHouses = R"PD(format_version = 1
house "crown" {
    dynasty = dynasty:crown
    people { p "peter" { born = 1672.05.30 head = yes father_name = name:male } }
}
house "test" {
    dynasty = dynasty:house
    people { p "head" { born = 1655 head = yes father_name = name:male }
             p "heir" { born = 1695 father = head } }
}
)PD";

inline std::string names_fixture() {
    std::string out = R"PD(format_version = 1
naming_rules "main" { parent_bonus = 10 grandparent_bonus = 5 }
given_name "male" {
    sex = male weight = 10 name_key = "name.male"
    patronymic_son_key = "name.son" patronymic_daughter_key = "name.daughter"
}
given_name "female" { sex = female weight = 10 name_key = "name.female" }
)PD";
    for (const auto* house : {"crown", "house", "outsider"}) {
        out += std::format("surname \"{}\" {{ dynasty = dynasty:{} male_key = \"surname.m\" "
                           "female_key = \"surname.f\" }}\n",
                           house,
                           house);
    }
    unsigned id = 0;
    for (const auto* sex : {"male", "female"}) {
        for (const auto* stage : {"child", "adolescent", "prime", "mature", "elder"}) {
            ++id;
            out += std::format("portrait \"{}-{}\" {{ sex = {} stage = {} portrait_id = {} }}\n",
                               sex,
                               stage,
                               sex,
                               stage,
                               id);
        }
    }
    return out;
}

inline data::MemorySource scenario_source() {
    data::MemorySource source("scenario fixture");
    source.add("dynasties/test.pd", R"PD(format_version = 1
dynasty "crown" { name_key = "dynasty.crown.name" }
dynasty "house" { name_key = "dynasty.house.name" }
dynasty "outsider" { name_key = "dynasty.outsider.name" }
)PD");
    source.add("provinces/test.pd", R"PD(format_version = 1
province "estate" { name_key = "province.estate.name" kind = province_kind:rural }
province_kind "rural" { owner_share_permille = 200 }
)PD");
    source.add("names/fixture.pd", names_fixture());
    source.add("scenarios/fixture/scenario.pd", kManifest);
    source.add("scenarios/fixture/houses.pd", kHouses);
    source.add("scenarios/fixture/goals.pd", R"PD(format_version = 1
goal "survive" { type = survive name_key = "goal.survive.name" desc_key = "goal.survive.desc" }
goal "sandbox" { type = sandbox name_key = "goal.sandbox.name" desc_key = "goal.sandbox.desc" }
)PD");
    source.add("scenarios/fixture/holdings.pd", R"PD(format_version = 1
trade_node "node" { slot = 1 name_key = "node.name" }
holding "estate" {
    province = province:estate
    kind = province_kind:rural
    owner_kind = crown
    trade_node = trade_node:node
    development = 1
    slots_total = 1
    population = {}
    capacity = {}
}
)PD");
    return source;
}

/// Same manifest as the population tests with the actual economy definitions and optional E10 rules.
inline data::MemorySource opening_source(bool with_court, bool shared_crown = false) {
    auto source = scenario_source();
    const auto shipped = court_fixture::shipped_source(with_court);
    const auto files = shipped.list_files();
    REQUIRE(files.has_value());
    for (const auto& file : files.value()) {
        auto body = shipped.read_file(file);
        REQUIRE(body.has_value());
        if (shared_crown && file == "economy/rules.pd") {
            court_fixture::replace_once(
                body.value(), "crown_account_mode = separate", "crown_account_mode = emperor_dynasty");
        }
        source.add(file, std::move(body).value());
    }
    // The full economy already defines the rural province kind.
    auto provinces = source.read_file("provinces/test.pd");
    REQUIRE(provinces.has_value());
    court_fixture::replace_once(
        provinces.value(), R"(province_kind "rural" { owner_share_permille = 200 })", "");
    source.add("provinces/test.pd", std::move(provinces).value());
    return source;
}

inline bool has_error(const std::vector<data::LoadError>& errors,
                      data::ErrorCode code,
                      std::string_view file,
                      std::string_view text) {
    return std::ranges::any_of(errors, [&](const data::LoadError& error) {
        return error.diagnostic.code == code && error.file == file && error.diagnostic.pos.line > 0 &&
               error.diagnostic.pos.column > 0 && error.diagnostic.message.find(text) != std::string::npos;
    });
}

}  // namespace pat::scenario_fixture
