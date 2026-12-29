#include "pat/content/ai_content.hpp"
#include "pat/content/army_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/sim/court_rules.hpp"
#include "pat/sim/names.hpp"
#include "pat/sim/religion/tables.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

TEST_CASE("m1: the shipped 1703 roster and opening content") {
    using namespace pat;

    const auto loaded = content::load_scenario(std::filesystem::path(PATRIARCH_DATA_DIR), "m1");
    if (!loaded) {
        INFO(content::format_errors(loaded.error()));
        REQUIRE(loaded.has_value());
    }
    const auto& scenario = loaded.value();
    const auto built = content::build_scenario_world(scenario, 7);
    if (!built) {
        INFO(content::format_errors(built.error()));
        REQUIRE(built.has_value());
    }
    const auto& setup = built.value();
    const auto& world = setup.world;
    const auto& characters = world.characters();
    const auto person = [&](const std::string& key) {
        CAPTURE(key);
        REQUIRE(setup.people.contains(key));
        return setup.people.at(key);
    };

    const auto opening_day = sim::Date::from_ymd(1703, 1, 1);
    CHECK(scenario.start_date == opening_day);
    CHECK(world.today() == opening_day);
    CHECK(scenario.crown == "romanov");
    CHECK(scenario.emperor == "romanov.petr");
    CHECK(scenario.houses.size() == 7);
    REQUIRE(scenario.people_rules.has_value());
    const data::DirectorySource shipped{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto texts = loc::load_localization(shipped);
    REQUIRE(texts.ok());
    // The global pool excludes scenario-only surnames. Check both spellings and every case here.
    for (const auto& house : scenario.houses) {
        const auto* surname = sim::find_surname(scenario.people_rules->names, house.dynasty);
        REQUIRE(surname != nullptr);
        for (const auto& key : {surname->male_key, surname->female_key}) {
            CAPTURE(key);
            std::string nominative;
            CHECK(texts.localizer.format_to(nominative, key).ok());
            CHECK_FALSE(nominative.empty());
            for (const auto form : {loc::NameCase::Gen,
                                    loc::NameCase::Dat,
                                    loc::NameCase::Acc,
                                    loc::NameCase::Ins,
                                    loc::NameCase::Prep}) {
                CHECK(texts.localizer.has_name_form("ru", key, form));
            }
        }
    }
    CHECK(setup.dynasties.size() == 7);
    CHECK(world.dynasties().size() == 7);
    CHECK(setup.people.size() == 103);
    CHECK(world.living().size() == 103);
    CHECK(world.provinces().size() == 324);
    CHECK(world.treasury(sim::economy::AccountRef::crown()) == 10'000'000);

    const std::vector<std::string> playable{"golitsyn", "sheremetev", "menshikov"};
    CHECK(std::ranges::is_permutation(scenario.playable, playable));

    CHECK(std::ranges::count_if(scenario.houses, [](const auto& house) { return house.card.has_value(); }) ==
          6);
    for (const auto& house : scenario.houses) {
        CAPTURE(house.key);
        if (house.key == scenario.crown) {
            CHECK_FALSE(house.card.has_value());
            continue;
        }
        REQUIRE(house.card.has_value());
        const auto prefix = "scen.m1.house." + house.key;
        CHECK(house.card->blurb_key == prefix + ".blurb");
        CHECK(house.card->badge_key == prefix + ".badge");
        CHECK(house.card->region_key == prefix + ".region");
    }

    using sim::ai::Archetype;
    const content::AiAgentDefinition expected_agents[]{
        {"golitsyn", Archetype::Ambitious, content::AiAgentMode::Agent, 0},
        {"sheremetev", Archetype::Warrior, content::AiAgentMode::Agent, 0},
        {"menshikov", Archetype::Steward, content::AiAgentMode::Agent, 0},
        {"naryshkin", Archetype::Loyalist, content::AiAgentMode::Agent, 0},
        {"tikhorechensky", Archetype::Acquisitive, content::AiAgentMode::Agent, 0},
        {"klyuchegorsky", Archetype::Pious, content::AiAgentMode::Agent, 0},
    };
    CHECK(std::ranges::is_permutation(content::scenario_agents(scenario), expected_agents));

    const auto* army = content::scenario_army(scenario);
    REQUIRE(army != nullptr);
    const auto& military = army->military;
    CHECK(military.capital == "ru_moskva");
    CHECK(military.provinces.size() == world.provinces().size());
    struct StartingArmy {
        const char* id;
        const char* province;
        content::MilitaryTag tag;
    };
    constexpr StartingArmy armies[]{
        {"crown_guard", "ru_moskva", content::MilitaryTag::Guard},
        {"crown_field", "ru_kolomna", content::MilitaryTag::Regular},
    };
    CHECK(military.armies.size() == std::size(armies));
    for (const auto& expected : armies) {
        CAPTURE(expected.id);
        const auto row = std::ranges::find(military.armies, expected.id, &content::MilitaryArmy::id);
        REQUIRE(row != military.armies.end());
        CHECK(row->owner == content::MilitaryOwner::Crown);
        CHECK(row->province == expected.province);
        CHECK(row->tag == expected.tag);
    }

    REQUIRE(scenario.people_rules.has_value());
    const auto& succession = scenario.people_rules->succession;
    struct House {
        const char* key;
        const char* head;
        const char* heir;
        int people;
        int holdings;
        sim::economy::Kopecks treasury;
        sim::SuccessionLaw law;
    };
    using sim::SuccessionLaw;
    constexpr House houses[]{
        {"romanov", "romanov.petr", "romanov.aleksei", 2, 0, 0, SuccessionLaw::Majorat},
        {"golitsyn", "golitsyn.head", "golitsyn.andrei", 23, 4, 2'000'000, SuccessionLaw::Majorat},
        {"sheremetev", "sheremetev.head", "sheremetev.fedor", 22, 4, 2'500'000, SuccessionLaw::FamilyCouncil},
        {"menshikov", "menshikov.head", "menshikov.semyon", 13, 4, 3'000'000, SuccessionLaw::Appointment},
        {"naryshkin", "naryshkin.head", "naryshkin.dmitry", 15, 4, 1'500'000, SuccessionLaw::Majorat},
        {"tikhorechensky",
         "tikhorechensky.head",
         "tikhorechensky.leonty",
         14,
         0,
         100'000,
         SuccessionLaw::Majorat},
        {"klyuchegorsky",
         "klyuchegorsky.head",
         "klyuchegorsky.artemy",
         14,
         0,
         100'000,
         SuccessionLaw::Majorat},
    };
    for (const auto& house : houses) {
        CAPTURE(house.key);
        REQUIRE(setup.dynasties.contains(house.key));
        const auto dynasty = setup.dynasties.at(house.key);
        const auto head = person(house.head);
        const auto heir = person(house.heir);
        CHECK(world.dynasties().head[dynasty.index()] == head);
        CHECK(std::ranges::count(characters.dynasty, dynasty) == house.people);
        CHECK(std::ranges::count(world.provinces().owner, dynasty) == house.holdings);
        CHECK(world.treasury(sim::economy::AccountRef::of(dynasty)) == house.treasury);
        CHECK(world.dynasties().succession_law[dynasty.index()] == house.law);
        const auto result = sim::resolve_successor(world, succession, dynasty, head);
        CHECK(result.lawful_heir == heir);
        if (house.law == SuccessionLaw::Appointment) {
            const auto* family = world.family_succession(dynasty);
            REQUIRE(family != nullptr);
            CHECK(family->designated_heir == heir);
            CHECK(result.winner == heir);
        }
    }

    // Keep the accepted roster's identity and scenario flags keyed independently of numeric IDs.
    struct OriginalPerson {
        const char* key;
        const char* name;
        bool head;
        bool heir;
        bool historical;
    };
    constexpr OriginalPerson original_people[]{
        {"romanov.petr", "petr", true, false, true},
        {"romanov.aleksei", "aleksei", false, true, true},
        {"golitsyn.head", "matvei", true, false, false},
        {"golitsyn.andrei", "andrei", false, true, false},
        {"golitsyn.lev", "lev", false, false, false},
        {"golitsyn.darya", "darya", false, false, false},
        {"golitsyn.ivan", "ivan", false, false, false},
        {"golitsyn.elena", "elena", false, false, false},
        {"golitsyn.kirill", "kirill", false, false, false},
        {"golitsyn.anna", "anna", false, false, false},
        {"golitsyn.yakov", "yakov", false, false, false},
        {"golitsyn.evdokia", "evdokia", false, false, false},
        {"golitsyn.xenia", "xenia", false, false, false},
        {"sheremetev.head", "grigory", true, false, false},
        {"sheremetev.fedor", "fedor", false, false, false},
        {"sheremetev.ilya", "ilya", false, false, false},
        {"sheremetev.stepan", "stepan", false, false, false},
        {"sheremetev.ulyana", "ulyana", false, false, false},
        {"sheremetev.boris", "boris", false, false, false},
        {"sheremetev.irina", "irina", false, false, false},
        {"sheremetev.pavel", "pavel", false, false, false},
        {"sheremetev.maria", "maria", false, false, false},
        {"sheremetev.anastasia", "anastasia", false, false, false},
        {"menshikov.head", "nikita", true, false, false},
        {"menshikov.semyon", "semyon", false, true, false},
        {"menshikov.agrafena", "agrafena", false, false, false},
        {"menshikov.timofei", "timofei", false, false, false},
        {"menshikov.varvara", "varvara", false, false, false},
        {"menshikov.larion", "larion", false, false, false},
        {"menshikov.agafya", "agafya", false, false, false},
        {"menshikov.natalya", "natalya", false, false, false},
        {"naryshkin.head", "vasily", true, false, false},
        {"naryshkin.dmitry", "dmitry", false, true, false},
        {"naryshkin.anna", "anna", false, false, false},
        {"naryshkin.mikhail", "mikhail", false, false, false},
        {"naryshkin.aleksei", "aleksei", false, false, false},
        {"naryshkin.marfa", "marfa", false, false, false},
        {"naryshkin.matvei", "matvei", false, false, false},
        {"naryshkin.efrosinya", "efrosinya", false, false, false},
        {"naryshkin.praskovya", "praskovya", false, false, false},
        {"naryshkin.feodosia", "feodosia", false, false, false},
        {"tikhorechensky.head", "yury", true, false, false},
        {"tikhorechensky.leonty", "leonty", false, false, false},
        {"tikhorechensky.pelageya", "pelageya", false, false, false},
        {"tikhorechensky.aksinya", "aksinya", false, false, false},
        {"tikhorechensky.vladimir", "vladimir", false, false, false},
        {"tikhorechensky.vera", "vera", false, false, false},
        {"tikhorechensky.kozma", "kozma", false, false, false},
        {"tikhorechensky.sofya", "sofya", false, false, false},
        {"klyuchegorsky.head", "afanasy", true, false, false},
        {"klyuchegorsky.nadezhda", "nadezhda", false, false, false},
        {"klyuchegorsky.artemy", "artemy", false, false, false},
        {"klyuchegorsky.ekaterina", "ekaterina", false, false, false},
        {"klyuchegorsky.nikita", "nikita", false, false, false},
        {"klyuchegorsky.alexandra", "alexandra", false, false, false},
        {"klyuchegorsky.yefim", "yefim", false, false, false},
        {"klyuchegorsky.tatyana", "tatyana", false, false, false},
    };
    struct ServiceHouse {
        const char* key;
        int men;
        int women;
    };
    constexpr ServiceHouse service_houses[]{
        {"golitsyn", 9, 3},
        {"sheremetev", 9, 3},
        {"menshikov", 2, 3},
        {"naryshkin", 2, 3},
        {"tikhorechensky", 2, 4},
        {"klyuchegorsky", 2, 4},
    };
    std::vector<sim::CharacterId> service_people;
    int service_men = 0;
    int service_women = 0;
    int senior_service_men = 0;
    int senior_warriors = 0;
    int senior_scholars = 0;
    for (const auto& house : scenario.houses) {
        int men = 0;
        int women = 0;
        int senior_men = 0;
        for (const auto& row : house.people) {
            const auto key = house.key + "." + row.key;
            CAPTURE(key);
            const auto id = person(key);
            const auto original = std::ranges::find(original_people, key, &OriginalPerson::key);
            if (original != std::end(original_people)) {
                CHECK(row.name == original->name);
                CHECK(row.head == original->head);
                CHECK(row.heir == original->heir);
                CHECK(row.historical == original->historical);
                const auto* name = sim::find_given_name(scenario.people_rules->names, original->name);
                REQUIRE(name != nullptr);
                const auto index =
                    static_cast<std::size_t>(name - scenario.people_rules->names.given_names.data());
                CHECK(characters.name[id.index()] == scenario.people_rules->name_ids[index]);
                continue;
            }
            CHECK(row.key.starts_with("svc_"));
            CHECK_FALSE(row.head);
            CHECK_FALSE(row.heir);
            CHECK_FALSE(row.historical);
            service_people.push_back(id);
            const auto age = sim::age_years(characters.birth_date[id.index()], opening_day);
            if (row.sex == sim::Sex::Male) {
                ++men;
                ++service_men;
                if (house.key == "golitsyn" || house.key == "sheremetev") {
                    CHECK(age >= 26);
                    CHECK(age <= 42);
                    if (age >= 30) {
                        ++senior_service_men;
                        ++senior_men;
                        const auto& skills = characters.skills[id.index()];
                        senior_warriors += skills[static_cast<std::size_t>(sim::Skill::Martial)] >=
                                           core::Fixed32::from_int(14);
                        senior_scholars += skills[static_cast<std::size_t>(sim::Skill::Learning)] >=
                                           core::Fixed32::from_int(10);
                    }
                } else {
                    CHECK(age >= 25);
                    CHECK(age <= ((house.key == "menshikov" || house.key == "naryshkin") ? 39 : 36));
                }
            } else {
                ++women;
                ++service_women;
                CHECK(age >= 19);
                CHECK(age <= 39);
            }
        }
        if (house.key == scenario.crown) {
            CHECK(men == 0);
            CHECK(women == 0);
        } else {
            const auto expected = std::ranges::find(service_houses, house.key, &ServiceHouse::key);
            REQUIRE(expected != std::end(service_houses));
            CHECK(men == expected->men);
            CHECK(women == expected->women);
            if (house.key == "golitsyn" || house.key == "sheremetev") {
                CHECK(senior_men == 8);
            }
        }
    }
    CHECK(service_people.size() == 46);
    CHECK(service_men == 26);
    CHECK(service_women == 20);
    CHECK(senior_service_men == 16);
    CHECK(senior_warriors >= 7);
    CHECK(senior_scholars >= 3);
    for (const auto& original : original_people) {
        CHECK(setup.people.contains(original.key));
    }

    struct Parents {
        const char* child;
        const char* father;
        const char* mother;
    };
    CHECK(characters.father[person("romanov.aleksei").index()] == person("romanov.petr"));
    constexpr Parents parents[]{
        {"golitsyn.andrei", "golitsyn.head", "sheremetev.maria"},
        {"golitsyn.lev", "golitsyn.andrei", "tikhorechensky.sofya"},
        {"sheremetev.ilya", "sheremetev.fedor", "klyuchegorsky.tatyana"},
        {"menshikov.semyon", "menshikov.head", "golitsyn.evdokia"},
        {"naryshkin.mikhail", "naryshkin.dmitry", "menshikov.natalya"},
        {"tikhorechensky.leonty", "tikhorechensky.head", "sheremetev.anastasia"},
        {"klyuchegorsky.artemy", "klyuchegorsky.head", "naryshkin.feodosia"},
    };
    for (const auto& row : parents) {
        CAPTURE(row.child);
        const auto child = person(row.child);
        CHECK(characters.father[child.index()] == person(row.father));
        CHECK(characters.mother[child.index()] == person(row.mother));
    }

    struct Marriage {
        const char* groom;
        const char* bride;
    };
    constexpr Marriage marriages[]{
        {"golitsyn.head", "sheremetev.maria"},
        {"golitsyn.andrei", "tikhorechensky.sofya"},
        {"sheremetev.head", "naryshkin.praskovya"},
        {"sheremetev.fedor", "klyuchegorsky.tatyana"},
        {"menshikov.head", "golitsyn.evdokia"},
        {"naryshkin.head", "golitsyn.xenia"},
        {"naryshkin.dmitry", "menshikov.natalya"},
        {"tikhorechensky.head", "sheremetev.anastasia"},
        {"klyuchegorsky.head", "naryshkin.feodosia"},
    };
    CHECK(world.family().marriages.size() == std::size(marriages) + 16);
    for (const auto& pair : marriages) {
        CAPTURE(pair.groom);
        CAPTURE(pair.bride);
        const auto groom = person(pair.groom);
        const auto bride = person(pair.bride);
        CHECK(characters.spouse[groom.index()] == bride);
        CHECK(characters.spouse[bride.index()] == groom);
        const auto marriage = std::ranges::find_if(world.family().marriages, [&](const auto& row) {
            return row.groom == groom && row.bride == bride;
        });
        REQUIRE(marriage != world.family().marriages.end());
        CHECK(marriage->groom_house != marriage->bride_house);
    }

    // Loading/building above checks every dated wedding with the shared marriage rules.
    // Each additional marriage must join two new adults from different houses.
    int service_marriages = 0;
    for (const auto& marriage : world.family().marriages) {
        const bool new_groom = std::ranges::find(service_people, marriage.groom) != service_people.end();
        const bool new_bride = std::ranges::find(service_people, marriage.bride) != service_people.end();
        CHECK(new_groom == new_bride);
        if (!new_groom || !new_bride) {
            continue;
        }
        ++service_marriages;
        CHECK(marriage.groom_house != marriage.bride_house);
        CHECK(characters.sex[marriage.groom.index()] == sim::Sex::Male);
        CHECK(characters.sex[marriage.bride.index()] == sim::Sex::Female);
        CHECK(sim::age_years(characters.birth_date[marriage.groom.index()], opening_day) >= 18);
        CHECK(sim::age_years(characters.birth_date[marriage.bride.index()], opening_day) >= 18);
        CHECK(characters.spouse[marriage.groom.index()] == marriage.bride);
        CHECK(characters.spouse[marriage.bride.index()] == marriage.groom);
    }
    CHECK(service_marriages == 16);
    CHECK(std::ranges::count_if(service_people, [&](const auto id) {
              return characters.sex[id.index()] == sim::Sex::Female && !characters.spouse[id.index()].valid();
          }) == 4);

    const auto session = content::SessionContent::from_roster(scenario, setup);
    REQUIRE(world.religion_enabled());
    REQUIRE(session.religion_rules != nullptr);
    CHECK(world.religion_rules_hash() == session.religion_rules->hash());
    namespace rel = sim::religion;
    const auto* orthodox = session.religion_rules->find_faith("orthodox");
    const auto* old_believers = session.religion_rules->find_faith("old_believers");
    REQUIRE(orthodox != nullptr);
    REQUIRE(old_believers != nullptr);
    CHECK(world.religion().meta.official_faith == orthodox->id);
    CHECK(world.religion().church.policy == rel::ChurchPolicy::Normal);

    constexpr const char* faithful_houses[]{"golitsyn", "menshikov", "naryshkin", "sheremetev"};
    CHECK(world.religion().dynasties.size() == std::size(faithful_houses));
    for (const auto* key : faithful_houses) {
        CAPTURE(key);
        const auto* row = world.find_dynasty_faith(setup.dynasties.at(key));
        REQUIRE(row != nullptr);
        CHECK(row->faith == orthodox->id);
        CHECK(row->stance == rel::FaithStance::Support);
        CHECK(row->favor_x100 == 5000);
        CHECK(row->since == opening_day);
    }

    constexpr const char* mixed_provinces[]{
        "ru_borovsk",
        "ru_dmitrov",
        "ru_iaroslavl",
        "ru_iurev_polskii",
        "ru_kashira",
        "ru_klin",
        "ru_kolomna",
        "ru_maloiaroslavets",
        "ru_moskva",
        "ru_mozhaisk",
        "ru_pereslavl_zalesskii",
        "ru_rostov",
        "ru_ruza",
        "ru_serpukhov",
        "ru_suzdal",
        "ru_tver",
        "ru_vereia",
        "ru_vladimir",
        "ru_volok_lamskii",
        "ru_zvenigorod",
    };
    const std::array<std::uint8_t, rel::kMaxShareSlots> mixed_faiths{
        orthodox->id, old_believers->id, rel::kEmptyFaith, rel::kEmptyFaith};
    constexpr std::array<std::uint16_t, rel::kMaxShareSlots> mixed_shares{920, 80, 0, 0};
    CHECK(world.religion().provinces.size() == std::size(mixed_provinces));
    for (const auto* key : mixed_provinces) {
        CAPTURE(key);
        REQUIRE(setup.provinces.contains(key));
        const auto* row = world.find_province_faith(setup.provinces.at(key));
        REQUIRE(row != nullptr);
        CHECK(row->faith == mixed_faiths);
        CHECK(row->share_pm == mixed_shares);
    }

    REQUIRE(session.court_rules != nullptr);
    struct Appointment {
        const char* type;
        std::uint32_t locus;
        const char* holder;
    };
    constexpr Appointment appointments[]{
        {"duma_boyar", 0, "golitsyn.head"},
        {"guards_colonel", 0, "sheremetev.head"},
        {"treasurer", 0, "menshikov.head"},
        {"guards_colonel", 1, "naryshkin.head"},
        {"orderly", 0, "tikhorechensky.head"},
    };
    CHECK(world.court().offices.size() == std::size(appointments));
    const auto& office_types = session.court_rules->offices;

    struct AdditionalWarrior {
        const char* key;
        int age;
    };
    constexpr AdditionalWarrior additional_warriors[]{
        {"golitsyn.svc_stepan", 30},
        {"sheremetev.svc_andrei", 32},
    };
    for (const auto& warrior : additional_warriors) {
        CAPTURE(warrior.key);
        const auto id = person(warrior.key);
        CHECK(sim::age_years(characters.birth_date[id.index()], opening_day) == warrior.age);
        CHECK(characters.sex[id.index()] == sim::Sex::Male);
        CHECK_FALSE(characters.spouse[id.index()].valid());
        CHECK(characters.skills[id.index()][static_cast<std::size_t>(sim::Skill::Martial)] ==
              core::Fixed32::from_int(14));
        for (const auto* office_id : {"general", "duma_boyar"}) {
            CAPTURE(office_id);
            const auto type = std::ranges::find_if(
                office_types, [&](const auto& office) { return office.id == office_id; });
            REQUIRE(type != office_types.end());
            const auto locus = type->id == "duma_boyar" ? 1U : 0U;
            CHECK(sim::check_office_eligibility(world, *session.court_rules, type->slot, locus, id).empty());
        }
    }

    for (const auto& assignment : appointments) {
        CAPTURE(assignment.type);
        CAPTURE(assignment.locus);
        const auto type = std::ranges::find_if(
            office_types, [&](const auto& office) { return office.id == assignment.type; });
        REQUIRE(type != office_types.end());
        const auto* office = world.court_office_at(type->slot, assignment.locus);
        REQUIRE(office != nullptr);
        CHECK(office->holder == person(assignment.holder));
        CHECK_FALSE((office->flags & sim::court::kOfficeExceptional) != 0);
    }
}

TEST_CASE("m1: the legacy observer leaves religion disabled") {
    using namespace pat;

    const auto map = mapdata::generate_map(content::m1_map_params());
    const auto loaded = content::load_m1_scenario(PATRIARCH_DATA_DIR, map, 7);
    REQUIRE_MESSAGE(loaded.has_value(), (loaded.has_value() ? "" : loaded.error().message));
    CHECK_FALSE(loaded.value().world.religion_enabled());
    CHECK(content::SessionContent::from_scenario(loaded.value()).religion_rules == nullptr);
}
