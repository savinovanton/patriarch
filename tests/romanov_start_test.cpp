#include "pat/content/scenario_content.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "scenario_source.hpp"

namespace {

using namespace pat;

constexpr auto kRomanovFile = "scenarios/m1/romanov.pd";
constexpr auto kMaleNamesFile = "names/given_male.pd";

}  // namespace

TEST_CASE("scenario: shipped Romanov opening builds the emperor and his lawful heir") {
    const data::DirectorySource shipped{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto romanov = shipped.read_file(kRomanovFile);
    const auto names = shipped.read_file(kMaleNamesFile);
    REQUIRE(romanov.has_value());
    REQUIRE(names.has_value());

    auto source = scenario_fixture::scenario_source();
    auto manifest = std::string(scenario_fixture::kManifest);
    court_fixture::replace_once(manifest, "crown = dynasty:crown", "crown = dynasty:romanov");
    court_fixture::replace_once(manifest, "emperor = person:crown.peter", "emperor = person:romanov.petr");
    court_fixture::replace_once(manifest, R"("holdings.pd" ])", R"("holdings.pd" "romanov.pd" ])");
    source.add("scenarios/fixture/scenario.pd", manifest);
    const std::string_view fixture_houses = scenario_fixture::kHouses;
    const auto test_house = fixture_houses.find(R"(house "test")");
    REQUIRE(test_house != std::string_view::npos);
    source.add("scenarios/fixture/houses.pd",
               "format_version = 1\n" + std::string(fixture_houses.substr(test_house)));
    source.add("scenarios/fixture/romanov.pd", romanov.value());
    source.add(kMaleNamesFile, names.value());

    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE(loaded.has_value());
    const auto& definition = loaded.value();
    CHECK(definition.crown == "romanov");
    CHECK(definition.emperor == "romanov.petr");
    CHECK(definition.playable == std::vector<std::string>{"house"});
    const auto house = std::ranges::find(definition.houses, "romanov", &content::ScenarioHouse::key);
    REQUIRE(house != definition.houses.end());
    CHECK(house->dynasty == "romanov");
    REQUIRE(house->people.size() == 2);
    const auto petr_def = std::ranges::find(house->people, "petr", &content::ScenarioPerson::key);
    const auto aleksei_def = std::ranges::find(house->people, "aleksei", &content::ScenarioPerson::key);
    REQUIRE(petr_def != house->people.end());
    REQUIRE(aleksei_def != house->people.end());
    CHECK(petr_def->historical);
    CHECK(aleksei_def->historical);
    CHECK(petr_def->father_name == "aleksei");
    CHECK(aleksei_def->heir);

    const auto built = content::build_people(definition, 395);
    REQUIRE(built.has_value());
    const auto& setup = built.value();
    const auto& world = setup.world;
    const auto& people = world.characters();
    REQUIRE(setup.dynasties.contains("romanov"));
    REQUIRE(setup.people.contains("romanov.petr"));
    REQUIRE(setup.people.contains("romanov.aleksei"));
    const auto crown = setup.dynasties.at("romanov");
    const auto petr = setup.people.at("romanov.petr");
    const auto aleksei = setup.people.at("romanov.aleksei");
    CHECK(world.today() == sim::Date::from_ymd(1703, 1, 1));
    CHECK(world.is_alive(petr));
    CHECK(world.is_alive(aleksei));
    CHECK(people.dynasty[petr.index()] == crown);
    CHECK(people.dynasty[aleksei.index()] == crown);
    CHECK(people.birth_date[petr.index()] == sim::Date::from_ymd(1672, 5, 30));
    CHECK(people.birth_date[aleksei.index()] == sim::Date::from_ymd(1690, 2, 18));
    CHECK(sim::age_years(people.birth_date[petr.index()], world.today()) == 30);
    CHECK(sim::age_years(people.birth_date[aleksei.index()], world.today()) == 12);
    CHECK_FALSE(people.father[petr.index()].valid());
    CHECK(people.father[aleksei.index()] == petr);
    CHECK(sim::kin::children_of(world, petr) == std::vector{aleksei});
    CHECK_FALSE(people.spouse[petr.index()].valid());
    CHECK_FALSE(people.spouse[aleksei.index()].valid());
    CHECK(world.family().marriages.empty());

    REQUIRE(definition.people_rules.has_value());
    const auto& rules = *definition.people_rules;
    const auto check_name = [&](sim::CharacterId person,
                                std::string_view given,
                                std::string_view father,
                                std::string_view patronymic) {
        const auto* name = sim::find_given_name(rules.names, given);
        REQUIRE(name != nullptr);
        const auto index = static_cast<std::size_t>(name - rules.names.given_names.data());
        CHECK(people.name[person.index()] == rules.name_ids.at(index));
        const auto keys = sim::person_name_keys(rules.names, given, father, "romanov", sim::Sex::Male);
        CHECK(keys.given == name->name_key);
        CHECK(keys.patronymic == patronymic);
        CHECK(keys.surname == "scen.m1.surname.romanov.male");
    };
    check_name(petr, "petr", petr_def->father_name, "name.patronymic.aleksei.son");
    check_name(aleksei, "aleksei", "petr", "name.patronymic.petr.son");

    CHECK(world.dynasties().head[crown.index()] == petr);
    CHECK(world.dynasties().succession_law[crown.index()] == sim::SuccessionLaw::Majorat);
    const auto succession = sim::resolve_successor(world, rules.succession, crown, petr);
    CHECK(succession.kind == sim::SuccessionKind::Successor);
    CHECK(succession.lawful_heir == aleksei);
    CHECK(succession.winner == aleksei);
    CHECK(succession.minor);
    REQUIRE(succession.order.size() == 1);
    CHECK(succession.order.front().reason == sim::HeirReason::EldestSon);
}

TEST_CASE("scenario: ordinary content excludes the M1 roster even with shared legacy domains") {
    const data::DirectorySource shipped{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto dynasties = shipped.read_file("dynasties/m1.pd");
    const auto romanov = shipped.read_file(kRomanovFile);
    const auto names = shipped.read_file(kMaleNamesFile);
    REQUIRE(dynasties.has_value());
    REQUIRE(romanov.has_value());
    REQUIRE(names.has_value());

    const auto manifest = shipped.read_file("scenarios/m1/scenario.pd");
    REQUIRE(manifest.has_value());
    data::MemorySource source("unselected Romanov opening");
    source.add("scenarios/m1/scenario.pd", manifest.value());
    source.add("dynasties/m1.pd", dynasties.value());
    source.add(kRomanovFile, romanov.value());
    source.add(kMaleNamesFile, names.value());
    const auto loaded = data::load_content(source, data::content_schemas());
    REQUIRE(loaded.ok());
    CHECK(loaded.registry.find("dynasty", "menshikov") != nullptr);
    CHECK(loaded.registry.find("dynasty", "romanov") == nullptr);
    CHECK(loaded.registry.find("house", "romanov") == nullptr);
    CHECK(loaded.registry.find("surname", "romanov") == nullptr);
}
