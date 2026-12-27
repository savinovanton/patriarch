#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/sim/court/commands.hpp"
#include "pat/sim/court_text.hpp"

#include <doctest/doctest.h>

#include <format>
#include <string>
#include <string_view>

#include "court_fixture.hpp"
#include "scenario_source.hpp"

namespace {

using namespace pat;

data::MemorySource court_source(std::string_view assignments, int honor) {
    auto source = scenario_fixture::opening_source(true);
    auto manifest = std::string(scenario_fixture::kManifest);
    court_fixture::replace_once(manifest,
                                R"(includes = [ "goals.pd" "houses.pd" "holdings.pd" ])",
                                R"(includes = [ "goals.pd" "houses.pd" "holdings.pd" "offices.pd" ])");
    source.add("scenarios/fixture/scenario.pd", std::move(manifest));
    auto houses = std::string(scenario_fixture::kHouses);
    const std::string key = "dynasty = dynasty:house";
    houses.insert(houses.find(key) + key.size(), std::format("\n    honor = {}", honor));
    source.add("scenarios/fixture/houses.pd", std::move(houses));
    source.add("scenarios/fixture/offices.pd", "format_version = 1\n" + std::string(assignments));
    return source;
}

std::string assignment(std::string_view id, std::string_view holder, bool exceptional) {
    return std::format("office_assign \"{}\" {{ type = office:bedchamberman holder = person:{} "
                       "locus = 0 exceptional = {} }}\n",
                       id,
                       holder,
                       exceptional ? "yes" : "no");
}

void check_error(std::string_view assignments,
                 data::ErrorCode code,
                 std::string_view message,
                 std::string_view anchor,
                 std::string_view needle,
                 int honor = 0) {
    auto source = court_source(assignments, honor);
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    const auto pos =
        court_fixture::position_after("format_version = 1\n" + std::string(assignments), anchor, needle);
    bool found = false;
    for (const auto& error : loaded.error()) {
        if (error.file == "scenarios/fixture/offices.pd" && error.diagnostic.code == code &&
            error.diagnostic.message.find(message) != std::string::npos) {
            CHECK(error.diagnostic.pos.line == pos.line);
            CHECK(error.diagnostic.pos.column == pos.column);
            found = true;
        }
    }
    INFO(content::format_errors(loaded.error()));
    CHECK(found);
}

}  // namespace

TEST_CASE("scenario opening court: rules lint validates family and appointee references statically") {
    auto source = court_source(assignment("first", "test.head", false), 200);
    SUBCASE("valid court and estate definitions") {
        const data::ContentSource* roots[]{&source};
        const auto errors = content::lint_scenarios(roots, true);
        INFO(content::format_errors(errors));
        CHECK(errors.empty());
    }
    SUBCASE("a parent must be old enough") {
        auto houses = source.read_file("scenarios/fixture/houses.pd");
        REQUIRE(houses.has_value());
        court_fixture::replace_once(houses.value(), "born = 1695", "born = 1665");
        source.add("scenarios/fixture/houses.pd", std::move(houses).value());
        const data::ContentSource* roots[]{&source};
        const auto errors = content::lint_scenarios(roots, true);
        INFO(content::format_errors(errors));
        CHECK(scenario_fixture::has_error(
            errors, data::ErrorCode::ScenarioParent, "scenarios/fixture/houses.pd", "at least 15"));
    }
    SUBCASE("an appointee must name a scenario person") {
        source = court_source(assignment("first", "test.missing", false), 200);
        const data::ContentSource* roots[]{&source};
        const auto errors = content::lint_scenarios(roots, true);
        INFO(content::format_errors(errors));
        CHECK(scenario_fixture::has_error(errors,
                                          data::ErrorCode::ScenarioReference,
                                          "scenarios/fixture/offices.pd",
                                          "unknown scenario person"));
    }
}

TEST_CASE("scenario opening court: system appointments and exceptional rank are deterministic") {
    const auto check = [](int honor, bool exceptional) {
        auto source = court_source(assignment("first", "test.head", exceptional), honor);
        const auto loaded = content::load_scenario(source, "fixture");
        INFO((loaded.has_value() ? std::string{} : content::format_errors(loaded.error())));
        REQUIRE(loaded.has_value());
        const auto first = content::build_scenario_world(loaded.value(), 395);
        const auto second = content::build_scenario_world(loaded.value(), 395);
        REQUIRE(first.has_value());
        REQUIRE(second.has_value());
        const auto& setup = first.value();
        const auto* office = setup.world.court_office_at(1, 0);
        REQUIRE(office != nullptr);
        CHECK(office->holder == setup.people.at("test.head"));
        CHECK_FALSE(office->appointer.valid());
        CHECK(((office->flags & sim::court::kOfficeExceptional) != 0) == exceptional);
        std::size_t appointments = 0;
        for (const auto& command : setup.log) {
            if (sim::type_of(command) == sim::CommandType::AssignOffice) {
                CHECK_FALSE(command.actor.valid());
                ++appointments;
            }
        }
        CHECK(appointments == 1);
        CHECK(setup.world.compute_hash() == second.value().world.compute_hash());
    };
    check(200, false);
    check(0, true);
}

TEST_CASE("scenario opening court: a listed seat uses its province and opening date without an economy") {
    constexpr auto seat = R"(office_seat "estate" { type = office:governor province = province:estate })";
    check_error(seat, data::ErrorCode::ScenarioOffice, "no_such_seat", "office_seat", "province =");
    auto source = court_source(seat, 0);
    auto manifest = source.read_file("scenarios/fixture/scenario.pd");
    REQUIRE(manifest.has_value());
    court_fixture::replace_once(manifest.value(), "1703.01.01", "1708.12.18");
    source.add("scenarios/fixture/scenario.pd", std::move(manifest).value());
    const auto loaded = content::load_scenario(source, "fixture");
    INFO((loaded.has_value() ? std::string{} : content::format_errors(loaded.error())));
    REQUIRE(loaded.has_value());
    auto built = content::build_scenario_world(loaded.value(), 395);
    REQUIRE(built.has_value());
    auto& setup = built.value();
    REQUIRE(setup.provinces.contains("estate"));
    const auto seat_id = setup.provinces.at("estate").value();
    const auto session = content::SessionContent::from_roster(loaded.value(), setup);
    CHECK_FALSE(session.supports_economy_state());
    REQUIRE(session.court_rules != nullptr);
    CHECK(sim::court_emperor(setup.world, session.emperor_source.get()) == setup.people.at("crown.peter"));
    auto simulation = content::assemble_session(session, std::move(setup.world));
    CHECK(simulation.court_rules() == session.court_rules);
    CHECK(simulation.world().court_vacancy_at(6, seat_id) != nullptr);
}

TEST_CASE("scenario opening court: reject rank without exception and hard age even with exception") {
    // Rules lint resolves the appointee; rank eligibility still belongs to the full opening replay.
    const auto source = court_source(assignment("first", "test.head", false), 0);
    const data::ContentSource* roots[]{&source};
    const auto errors = content::lint_scenarios(roots, true);
    INFO(content::format_errors(errors));
    CHECK(errors.empty());
    check_error(assignment("first", "test.head", false),
                data::ErrorCode::ScenarioOffice,
                "rank_too_low",
                "office_assign",
                "person:test.head");
    check_error(assignment("first", "test.heir", true),
                data::ErrorCode::ScenarioOffice,
                "too_young",
                "office_assign",
                "person:test.heir");
}

TEST_CASE("scenario opening court: house standing precedes appointments") {
    auto source = court_source(assignment("first", "test.head", false), 200);
    auto houses = source.read_file("scenarios/fixture/houses.pd");
    REQUIRE(houses.has_value());
    auto text = std::move(houses).value();
    court_fixture::replace_once(text, "honor = 200", "honor = 200 prestige = 42 unity = 60 influence = 12");
    source.add("scenarios/fixture/houses.pd", std::move(text));
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE(loaded.has_value());
    const auto built = content::build_scenario_world(loaded.value(), 395);
    REQUIRE(built.has_value());
    const auto& setup = built.value();
    const auto dynasty = setup.dynasties.at("house");
    const auto index = dynasty.index();
    CHECK(setup.world.dynasties().honor[index] == 210);
    CHECK(setup.world.dynasties().prestige[index] == core::Fixed32::from_int(42));
    CHECK(setup.world.dynasties().unity[index] == core::Fixed32::from_int(60));
    CHECK(setup.world.influence_x100(dynasty) == 1200);
}

TEST_CASE("scenario opening court: reject unknown people and occupied seats") {
    check_error(assignment("first", "test.missing", false),
                data::ErrorCode::ScenarioReference,
                "unknown scenario person",
                "office_assign",
                "person:test.missing");
    check_error(assignment("first", "test.head", false) + assignment("second", "crown.peter", false),
                data::ErrorCode::ScenarioOffice,
                "seat_occupied",
                "office_assign \"second\"",
                "locus",
                200);
}
