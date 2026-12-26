#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/data/content_schemas.hpp"
#include "pat/data/m1_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"
#include "pat/sim/kinship.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "court_fixture.hpp"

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
    people { p "peter" { born = 1672.05.30 head = yes father_name = name:male } }
}
house "test" {
    dynasty = dynasty:house
    people { p "head" { born = 1655 head = yes father_name = name:male }
             p "heir" { born = 1695 father = head } }
}
)PD";

constexpr auto kGenerations = R"PD(format_version = 1
house "crown" {
    dynasty = dynasty:crown
    people {
        p "ward" { born = 1690.01.01 father = test.eldest mother = wife }
        p "wife" { born = 1665.01.01 sex = female father = peter spouse = test.eldest married = 1687 }
        p "peter" { born = 1640.01.01 name = name:male father_name = name:male head = yes historical = yes }
    }
}
house "test" {
    dynasty = dynasty:house
    succession_law = appointment
    people {
        p "grandchild" { age = 9 father = youngest status = illegitimate }
        p "youngest" { born = 1671.01.01 father = founder }
        p "eldest" { born = 1661.01.01 father = founder spouse = crown.wife married = 1687 heir = yes
                     skills = { diplomacy = 14.5 } traits = [ trait:careful ]
                     education = { focus = skill:diplomacy level = 65 } }
        p "founder" { born = 1630.01.01 father_name = name:male head = yes }
    }
}
)PD";

std::string names_fixture() {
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

TEST_CASE("scenario: score history leaves room for a custom founder") {
    auto source = scenario_source();
    auto manifest = std::string(kManifest);
    std::string roster = "dynasty:house";
    std::string definitions = "format_version = 1\n";
    std::string houses = kHouses;
    for (int i = 1; i < 12; ++i) {
        const auto key = "other" + std::to_string(i);
        roster += " dynasty:" + key;
        definitions += std::format("dynasty \"{0}\" {{ name_key = \"dynasty.{0}.name\" }}\n", key);
        houses += std::format("house \"{0}\" {{ dynasty = dynasty:{0} people {{ p \"head\" {{ born = 1655 "
                              "head = yes father_name = name:male }} }} }}\n",
                              key);
    }
    source.add("dynasties/others.pd", std::move(definitions));
    source.add("scenarios/fixture/houses.pd", std::move(houses));
    const std::string list = "scored = [ dynasty:house ]";
    manifest.replace(manifest.find(list), list.size(), "scored = [ " + roster + " ]");
    source.add("scenarios/fixture/scenario.pd", std::move(manifest));
    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(has_error(loaded.error(),
                    data::ErrorCode::ScenarioSelection,
                    "scenarios/fixture/scenario.pd",
                    "including the player"));
}

TEST_CASE("scenario: load selected files in manifest order and type people input") {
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
    const auto& people = definition.houses[1].people;
    REQUIRE(people.size() == 2);
    CHECK(people[1].pos.line > definition.houses[1].pos.line);
    REQUIRE(people[1].father.has_value());
    CHECK(people[1].father->key == "test.head");
    REQUIRE(definition.goal_presets.size() == 1);
    CHECK(definition.goal_presets[0].key == "survive");
    REQUIRE(definition.includes.size() == 3);
    CHECK(definition.includes[0] == "scenarios/fixture/goals.pd");
    CHECK(definition.includes[1] == "scenarios/fixture/houses.pd");
    REQUIRE(definition.domain_objects.size() == 2);
    CHECK(definition.domain_objects[0].object.kind == data::kTradeNodeKind);
}

TEST_CASE("scenario: resolve court party membership and apply it to the starting world") {
    auto source = scenario_source();
    const auto baseline = content::load_scenario(source, "fixture");
    REQUIRE(baseline.has_value());
    const auto baseline_world = content::build_people(baseline.value(), 395);
    REQUIRE(baseline_world.has_value());

    const data::DirectorySource data_root{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto parties = data_root.read_file("court/parties.pd");
    REQUIRE(parties.has_value());
    source.add("court/parties.pd", parties.value());
    const auto unassigned = content::load_scenario(source, "fixture");
    REQUIRE(unassigned.has_value());
    const auto unassigned_world = content::build_people(unassigned.value(), 395);
    REQUIRE(unassigned_world.has_value());
    CHECK(unassigned_world.value().world.compute_hash() == baseline_world.value().world.compute_hash());

    for (const auto& [key, party] : {std::pair{"old_nobility", sim::court::Party::OldNobility},
                                     std::pair{"new_service", sim::court::Party::NewService}}) {
        auto houses = std::string(kHouses);
        const std::string_view dynasty = "dynasty = dynasty:house";
        houses.insert(houses.find(dynasty) + dynasty.size(),
                      std::format("\n    party = court_party:{}", key));
        source.add("scenarios/fixture/houses.pd", std::move(houses));

        const auto loaded = content::load_scenario(source, "fixture");
        REQUIRE(loaded.has_value());
        CHECK(loaded.value().houses[1].party == party);
        const auto built = content::build_people(loaded.value(), 395);
        REQUIRE(built.has_value());
        const auto& setup = built.value();
        const auto* row = setup.world.court_favor_row(setup.dynasties.at("house"));
        REQUIRE(row != nullptr);
        CHECK(row->party == party);
        CHECK(setup.world.court_favor_row(setup.dynasties.at("crown")) == nullptr);
        CHECK(setup.world.compute_hash() != unassigned_world.value().world.compute_hash());
    }
}

TEST_CASE("scenario: reject a referenced court party with an unsupported slot") {
    auto source = scenario_source();
    source.add("court/parties.pd", R"PD(format_version = 1
court_party "reserved" { slot = 4 name_key = "party.reserved" agenda_key = "party.reserved.agenda" }
)PD");
    auto houses = std::string(kHouses);
    const std::string_view dynasty = "dynasty = dynasty:house";
    houses.insert(houses.find(dynasty) + dynasty.size(), "\n    party = court_party:reserved");
    source.add("scenarios/fixture/houses.pd", std::move(houses));

    const auto loaded = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(loaded.has_value());
    CHECK(has_error(loaded.error(),
                    data::ErrorCode::ScenarioReference,
                    "scenarios/fixture/houses.pd",
                    "court party 'reserved' must have a slot in 1..3, got 4"));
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
          }) == 324);
}

TEST_CASE("scenario people: build three generations across houses with stable setup IDs and hash") {
    auto source = scenario_source();
    source.add("scenarios/fixture/houses.pd", kGenerations);
    auto succession = court_fixture::shipped_text("balance/succession.pd");
    court_fixture::replace_once(succession, "son_bonus = 30", "son_bonus = 37");
    source.add("balance/succession.pd", std::move(succession));
    source.add("skills/fixture.pd",
               "format_version = 1\nskill \"diplomacy\" { slot = 1 name_key = \"skill.diplomacy\" desc_key = "
               "\"skill.diplomacy.desc\" }");
    source.add("traits/fixture.pd",
               "format_version = 1\ntrait \"careful\" { slot = 1 name_key = \"trait.careful\" "
               "desc_key = \"trait.careful.desc\" category = personality }");
    const auto loaded = content::load_scenario(source, "fixture");
    if (!loaded) {
        INFO(content::format_errors(loaded.error()));
        REQUIRE(loaded.has_value());
    }
    const auto& definition = loaded.value();
    REQUIRE(definition.people_rules.has_value());
    CHECK(definition.people_rules->succession.son_bonus == 37);
    CHECK(definition.houses[0].people.back().historical);
    CHECK(definition.houses[0].people.back().father_name == "male");
    const auto built = content::build_people(definition, 927);
    REQUIRE(built.has_value());
    const auto& setup = built.value();
    auto reordered = definition;
    for (auto& house : reordered.houses) {
        std::ranges::reverse(house.people);
    }
    const auto rebuilt = content::build_people(reordered, 927);
    REQUIRE(rebuilt.has_value());
    CHECK(setup.people == rebuilt.value().people);
    CHECK(setup.log == rebuilt.value().log);
    CHECK(setup.world.compute_hash() == rebuilt.value().world.compute_hash());
    CHECK(setup.world.check_invariants().empty());

    const auto& world = setup.world;
    const auto& characters = world.characters();
    const auto crown = setup.dynasties.at("crown");
    const auto test = setup.dynasties.at("house");
    auto session = content::SessionContent::dynasty();
    REQUIRE(session.bind_score_roster(definition, setup));
    REQUIRE(session.scored.size() == 1);
    CHECK(session.scored.front() == test);
    auto invalid = definition;
    invalid.scored.push_back("missing");
    CHECK_FALSE(session.bind_score_roster(invalid, setup));
    CHECK(session.scored == std::vector{test});
    const auto id = [&](const char* key) { return setup.people.at(key); };
    const auto founder = id("test.founder");
    const auto eldest = id("test.eldest");
    const auto youngest = id("test.youngest");
    const auto wife = id("crown.wife");
    const auto ward = id("crown.ward");
    const auto grandchild = id("test.grandchild");
    CHECK(crown.value() == 0);
    CHECK(test.value() == 1);
    CHECK(eldest.value() == 3);
    CHECK(ward.value() == 4);
    CHECK(characters.father[ward.index()] == eldest);
    CHECK(characters.mother[ward.index()] == wife);
    const std::vector expected_children{eldest, youngest};
    CHECK(sim::kin::children_of(world, founder) == expected_children);
    CHECK(sim::kin::blood_degree(world, ward, grandchild) == 4);
    CHECK(characters.spouse[eldest.index()] == wife);
    CHECK(characters.spouse[wife.index()] == eldest);
    REQUIRE(world.family().marriages.size() == 1);
    CHECK(world.family().marriages.front().wedding.year() == 1687);
    CHECK(world.family().marriages.front().groom == eldest);
    CHECK(world.dynasties().head[test.index()] == founder);
    const auto expected_opinion =
        core::Fixed32::from_int(definition.people_rules->marriage.consequences.married_into_opinion);
    CHECK(world.get_opinion(founder, id("crown.peter")) == expected_opinion);
    CHECK(world.get_opinion(id("crown.peter"), founder) == expected_opinion);
    REQUIRE(world.family_succession(test) != nullptr);
    CHECK(world.family_succession(test)->designated_heir == eldest);
    CHECK(characters.name[eldest.index()].valid());
    CHECK(characters.portrait[eldest.index()] != 0);
    CHECK(characters.skills[eldest.index()][static_cast<std::size_t>(sim::Skill::Diplomacy)] ==
          core::Fixed32::from_ratio(29, 2));
    CHECK(characters.traits[eldest.index()][0] == 1);
    CHECK(characters.education_focus[eldest.index()] == 2);
    CHECK(characters.education_level[eldest.index()] == 65);
    CHECK(characters.legitimacy[grandchild.index()] == sim::Legitimacy::Illegitimate);
    CHECK(characters.birth_date[grandchild.index()] == sim::Date::from_ymd(1694, 1, 1));

    // The --roster / --player path binds people and goals, without installing M1 economy systems.
    CHECK_FALSE(session.has_content);
    CHECK(session.roster_goals);
    CHECK_FALSE(session.game_rules.offered_goals[static_cast<std::size_t>(sim::game::Goal::Office)]);
    auto playable = definition;
    playable.goal_presets.push_back({"office", "office", "goal.office.name", "goal.office.desc"});
    REQUIRE(session.bind_score_roster(playable, setup));
    auto player_world = setup.world;
    sim::game::Setup game;
    game.scenario_key = playable.key;
    game.start_date = player_world.today();
    game.player = test;
    REQUIRE(player_world.create_game(game, sim::game::Goal::Survive));
    auto player_session = content::assemble_session(session, std::move(player_world));
    REQUIRE(
        player_session.submit({test, sim::cmd::SetGoal{sim::game::kSecondarySlot, sim::game::Goal::Office}}));
    (void)player_session.tick();
    const auto* secondary = player_session.world().find_goal(sim::game::kSecondarySlot);
    REQUIRE(secondary != nullptr);
    CHECK(secondary->goal == sim::game::Goal::Office);
    CHECK_FALSE(player_session.world().economy_present());
}

TEST_CASE("scenario people: aggregate parent age, parent sex, name and date errors with source positions") {
    auto source = scenario_source();
    source.add("scenarios/fixture/houses.pd", R"PD(format_version = 1
house "crown" {
    dynasty = dynasty:crown
    people { p "peter" { born = 1640.01.01 head = yes father_name = name:male } }
}
house "test" {
    dynasty = dynasty:house
    people {
        p "head" { born = 1669.01.01 head = yes father_name = name:male }
        p "young" { born = 1680.01.01 sex = female father = head name = name:male }
        p "child" { born = 1688.01.01 father = young mother = crown.peter }
        p "future" { born = 1704.01.01 father = head }
        p "orphan" { born = 1690.01.01 spouse = young }
    }
}
)PD");
    const auto invalid = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(invalid.has_value());
    const auto& errors = invalid.error();
    constexpr auto file = "scenarios/fixture/houses.pd";
    CHECK(has_error(errors, data::ErrorCode::ScenarioParent, file, "at least 15"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioParent, file, "wrong sex"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioName, file, "wrong sex"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioName, file, "father_name"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioDate, file, "born"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioMarriage, file, "specified together"));
}

TEST_CASE("scenario people: check blood kinship and historical wedding age with ordinary E8 rules") {
    auto source = scenario_source();
    source.add("scenarios/fixture/houses.pd", R"PD(format_version = 1
house "crown" {
    dynasty = dynasty:crown
    people {
        p "peter" { born = 1635.01.01 head = yes father_name = name:male }
        p "bride" { born = 1660.01.01 sex = female father = peter }
        p "youth" { born = 1676.01.01 father = peter spouse = test.spouse married = 1691.01.01 }
    }
}
house "test" {
    dynasty = dynasty:house
    people {
        p "brother" { born = 1660.01.01 head = yes father = crown.peter
                      spouse = crown.bride married = 1690.01.01 }
        p "spouse" { born = 1663.01.01 sex = female father_name = name:male }
    }
}
)PD");
    const auto invalid = content::load_scenario(source, "fixture");
    REQUIRE_FALSE(invalid.has_value());
    const auto& errors = invalid.error();
    constexpr auto file = "scenarios/fixture/houses.pd";
    CHECK(has_error(errors, data::ErrorCode::ScenarioMarriage, file, "blood_kinship"));
    CHECK(has_error(errors, data::ErrorCode::ScenarioMarriage, file, "groom_too_young"));
}
