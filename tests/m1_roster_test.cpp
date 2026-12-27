#include "pat/content/ai_content.hpp"
#include "pat/content/army_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/loc/localizer.hpp"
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
    CHECK(setup.people.size() == 57);
    CHECK(world.living().size() == 57);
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
        {"golitsyn", "golitsyn.head", "golitsyn.andrei", 11, 4, 2'000'000, SuccessionLaw::Majorat},
        {"sheremetev", "sheremetev.head", "sheremetev.fedor", 10, 4, 2'500'000, SuccessionLaw::FamilyCouncil},
        {"menshikov", "menshikov.head", "menshikov.semyon", 8, 4, 3'000'000, SuccessionLaw::Appointment},
        {"naryshkin", "naryshkin.head", "naryshkin.dmitry", 10, 4, 1'500'000, SuccessionLaw::Majorat},
        {"tikhorechensky",
         "tikhorechensky.head",
         "tikhorechensky.leonty",
         8,
         0,
         100'000,
         SuccessionLaw::Majorat},
        {"klyuchegorsky",
         "klyuchegorsky.head",
         "klyuchegorsky.artemy",
         8,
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
    CHECK(world.family().marriages.size() == std::size(marriages));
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
