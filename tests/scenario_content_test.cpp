#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <string_view>

namespace {

using namespace pat;

constexpr auto kManifest = R"PD(format_version = 1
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

constexpr auto kHouses = R"PD(format_version = 1
house "crown" {
    dynasty = dynasty:crown
    people { p "peter" { born = 1672.05.30 head = yes } }
}
house "test" {
    dynasty = dynasty:house
    people { p "head" { born = 1655 head = yes }
             p "heir" { born = 1695 father = head } }
}
)PD";

data::MemorySource scenario_source() {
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

bool has_error(const std::vector<data::LoadError>& errors,
               data::ErrorCode code,
               std::string_view file,
               std::string_view text) {
    return std::ranges::any_of(errors, [&](const data::LoadError& error) {
        return error.diagnostic.code == code && error.file == file && error.diagnostic.pos.line > 0 &&
               error.diagnostic.pos.column > 0 && error.diagnostic.message.find(text) != std::string::npos;
    });
}

}  // namespace

TEST_CASE("scenario: load selected files in manifest order and preserve people input") {
    auto source = scenario_source();
    source.add("scenarios/fixture/unlisted.pd", "unused bytes");
    source.add("scenarios/other/scenario.pd", "another scenario with a malformed manifest");
    const auto loaded = content::load_scenario(source, "fixture");
    if (!loaded) {
        INFO(content::format_errors(loaded.error()));
        REQUIRE(loaded.has_value());
    }
    const auto& definition = loaded.value();
    CHECK(definition.key == "fixture");
    CHECK(definition.start_date == sim::Date::from_ymd(1703, 1, 1));
    CHECK(definition.crown == "crown");
    CHECK(definition.emperor == "crown.peter");
    REQUIRE(definition.houses.size() == 2);
    CHECK(definition.houses[0].key == "crown");
    CHECK(definition.houses[1].key == "test");
    const auto* raw = definition.houses[1].fields.find("people");
    REQUIRE(raw != nullptr);
    const auto* people = raw->get_if<data::RulesValue>();
    REQUIRE(people != nullptr);
    REQUIRE(people->value.entries.size() == 2);
    CHECK(people->value.entries[1].pos.line > definition.houses[1].pos.line);
    REQUIRE(definition.goal_presets.size() == 1);
    CHECK(definition.goal_presets[0].key == "survive");
    REQUIRE(definition.includes.size() == 3);
    CHECK(definition.includes[0] == "scenarios/fixture/goals.pd");
    CHECK(definition.includes[1] == "scenarios/fixture/houses.pd");
    REQUIRE(definition.domain_objects.size() == 2);
    CHECK(definition.domain_objects[0].object.kind == data::kTradeNodeKind);
}

TEST_CASE("scenario: malformed included data reports its file and source position") {
    auto source = scenario_source();
    source.add("scenarios/fixture/houses.pd", "format_version = 1\nunexpected \"key\" {}");
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(
        has_error(loaded.error(), data::ErrorCode::UnknownKind, "scenarios/fixture/houses.pd", "unexpected"));
}

TEST_CASE("scenario: aggregate integrity errors from the rejected corpus") {
    auto source = scenario_source();
    const data::DirectorySource corpus(std::filesystem::path(PATRIARCH_TEST_DATA_DIR) / "scenarios_bad");
    for (const auto* file : {"scenario.pd", "houses.pd", "holdings.pd"}) {
        const auto text = corpus.read_file(file);
        REQUIRE(text.has_value());
        source.add(std::string("scenarios/fixture/") + file, text.value());
    }
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    CAPTURE(content::format_errors(loaded.error()));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioReference, "scenarios/fixture/scenario.pd", "../other.pd"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioReference, "scenarios/fixture/scenario.pd", "missing.pd"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioReference, "scenarios/fixture/scenario.pd", "duplicate"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioReference, "scenarios/fixture/houses.pd", "trait:missing"));
    CHECK(has_error(loaded.error(),
                    data::ErrorCode::ScenarioOwnership,
                    "scenarios/fixture/holdings.pd",
                    "province 'estate'"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioSelection, "scenarios/fixture/scenario.pd", "default_goal"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioSelection, "scenarios/fixture/scenario.pd", "crown"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioHead, "scenarios/fixture/scenario.pd", "reserved"));
    CHECK(has_error(loaded.error(), data::ErrorCode::ScenarioHead, "scenarios/fixture/houses.pd", "adult"));
    CHECK(has_error(
        loaded.error(), data::ErrorCode::ScenarioHead, "scenarios/fixture/houses.pd", "exactly one"));
    CHECK(has_error(loaded.error(), data::ErrorCode::ScenarioDate, "scenarios/fixture/houses.pd", "born"));
}

TEST_CASE("scenario: ordinary content preserves legacy loading and scopes layered files") {
    auto base = scenario_source();
    const auto schemas = data::content_schemas();
    const auto before = data::load_content(base, schemas);
    REQUIRE(before.ok());
    CHECK(before.registry.find(data::kScenarioKind, "fixture") == nullptr);

    data::MemorySource mod("scenario mod");
    mod.add("scenarios/fixture/houses.pd", kHouses);
    const data::ContentSource* roots[]{&base, &mod};
    const auto after = data::load_content(roots, schemas);
    REQUIRE(after.ok());
    CHECK(before.registry.content_hash() == after.registry.content_hash());
    CHECK(content::lint_scenarios(roots, true).empty());

    mod.add("scenarios/legacy/unknown.pd", "format_version = 1\nunexpected \"key\" {}");
    const auto unscoped = data::load_content(roots, schemas);
    CHECK(has_error(
        unscoped.errors, data::ErrorCode::UnknownKind, "scenarios/legacy/unknown.pd", "unexpected"));
}

TEST_CASE("scenario: shipped m1_demo represents the legacy map and four houses") {
    const auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), "m1_demo");
    if (!loaded) {
        INFO(content::format_errors(loaded.error()));
        REQUIRE(loaded.has_value());
    }
    const auto& demo = loaded.value();
    CHECK(demo.legacy_demo);
    CHECK(demo.houses.size() == 4);
    CHECK(demo.playable.size() == 3);
    CHECK(demo.foundable_provinces.size() == 3);
    CHECK(demo.goal_presets.size() == 5);
    CHECK(demo.default_goal == "survive");
    CHECK(std::ranges::count_if(demo.domain_objects, [](const auto& domain) {
              return domain.object.kind == data::kHoldingKind;
          }) == 20);
}
