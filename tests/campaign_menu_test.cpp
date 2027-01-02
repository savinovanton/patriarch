#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/core/bytes.hpp"
#include "pat/data/content_source.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/character_portraits.hpp"
#include "pat/game/event_log_view.hpp"
#include "pat/game/family_tree.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/save.hpp"
#include "pat/ui/menu.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

TEST_CASE("Campaign menu shows the live opening roster, goals and founding options") {
    using namespace pat;

    const std::filesystem::path data_root(PATRIARCH_DATA_DIR);
    const data::DirectorySource source(data_root);
    const auto strings = loc::load_localization(source);
    REQUIRE(strings.ok());
    const auto& loc = strings.localizer;
    const auto prepared = content::prepare_campaign(data_root, 7, std::nullopt, nullptr);
    REQUIRE_MESSAGE(prepared.has_value(), (prepared.has_value() ? "" : prepared.error().message));
    const auto& campaign = prepared.value();
    REQUIRE(campaign.definition != nullptr);
    const auto menu = game::menu_new_game_from_scenario(*campaign.definition, campaign.world, loc);

    REQUIRE(menu.houses.size() == 3);
    CHECK(menu.start_date == "1 января 1703");
    CHECK(menu.houses[0].id == "golitsyn");
    CHECK(menu.houses[0].name == "Голицыны");
    CHECK(menu.houses[0].name_gen == "Голицыных");
    CHECK(menu.houses[0].head == "Матвей Иванович Голицын");
    CHECK(menu.houses[0].head_age == 55);
    CHECK(menu.houses[0].members == 23);
    CHECK(menu.houses[0].treasury == game::format_money(loc, 2'000'000));
    CHECK(menu.houses[0].prestige == "90 / 100");
    CHECK(menu.houses[0].heir == "Андрей Матвеевич Голицын");
    CHECK(menu.houses[0].region == "Можайск");
    CHECK(menu.houses[0].badge == "Старая знать");
    CHECK(menu.houses[0].line == loc.format("scen.m1.house.golitsyn.blurb"));
    CHECK_FALSE(menu.houses[0].portrait.empty());
    CHECK(menu.houses[1].id == "sheremetev");
    CHECK(menu.houses[1].heir == "Фёдор Григорьевич Шереметев");
    CHECK(menu.houses[2].id == "menshikov");
    CHECK(menu.houses[2].head == "Никита Петрович Меншиков");
    CHECK(menu.houses[2].head_age == 39);

    REQUIRE(menu.goals.size() == 5);
    CHECK(menu.goals[0].id == "survive");
    CHECK(menu.goals[1].id == "office");
    CHECK(menu.goals[2].id == "score");
    CHECK(menu.goals[2].title == "Величие рода");
    CHECK(menu.goals[3].id == "throne");
    CHECK(menu.goals[4].id == "sandbox");
    REQUIRE(menu.default_goal < menu.goals.size());
    CHECK(menu.goals[menu.default_goal].id == "survive");
    CHECK(menu.ai_difficulty == 2);
    CHECK(menu.difficulties.size() == 3);

    CHECK(menu.start_region == "Московский край");
    REQUIRE(menu.districts.size() == 20);
    CHECK(std::ranges::is_sorted(menu.districts, {}, &ui::MenuChoice::label));
    const auto contains = [&](std::string_view key) {
        return std::ranges::find(menu.districts, key, &ui::MenuChoice::id) != menu.districts.end();
    };
    CHECK(contains("ru_moskva"));
    CHECK(contains("ru_zvenigorod"));
    CHECK_FALSE(contains("ru_achinsk"));
    // A background crown district may have exactly the same economic kind as a starting estate.
    CHECK_FALSE(contains("ru_aleksin"));
    CHECK_FALSE(contains("ru_akhtyrka"));
    REQUIRE(menu.provinces.size() == 3);
    for (const auto& candidate : menu.provinces) {
        CHECK(contains(candidate.id));
    }
    CHECK(menu.provinces[0].id == "ru_maloiaroslavets");
    CHECK(menu.provinces[0].label == "Малоярославец");
    CHECK(menu.provinces[1].id == "ru_tver");
    CHECK(menu.provinces[2].id == "ru_vladimir");
    CHECK(menu.custom_defaults.name == "ivan");
    CHECK(menu.custom_defaults.patronymic == "petr");
    CHECK(menu.custom_defaults.province == menu.provinces.front().id);
    CHECK(menu.custom_defaults.family == 1);
    CHECK(menu.custom_defaults.look == 0);
    CHECK(menu.custom_defaults.faith == 0);
    CHECK(menu.custom_defaults.coat == 0);
    CHECK(menu.looks.size() == 1);
    CHECK(menu.faiths.size() == 2);
    CHECK(menu.families.size() == 2);

    const auto& session = campaign.session;
    CHECK(game::custom_house_error(menu.custom_defaults, session, loc).empty());
    CHECK_FALSE(game::custom_house_error({}, session, loc).empty());

    auto custom = menu.custom_defaults;
    custom.surname = "гОлИцЫн";
    CHECK(game::custom_house_error(custom, session, loc) ==
          loc.format("ui.menu.campaign.founder.error.texts"));
    custom = menu.custom_defaults;
    custom.patronymic = "anna";
    CHECK(game::custom_house_error(custom, session, loc) ==
          loc.format("ui.menu.campaign.founder.error.name"));
    custom = menu.custom_defaults;
    custom.province.clear();
    CHECK(game::custom_house_error(custom, session, loc) ==
          loc.format("ui.menu.campaign.founder.error.province"));
    custom = menu.custom_defaults;
    custom.look = 1;
    CHECK(game::custom_house_error(custom, session, loc) ==
          loc.format("ui.menu.campaign.founder.error.options"));

    const auto& definition = *campaign.definition;
    REQUIRE(definition.registry != nullptr);
    const auto* golitsyn = definition.registry->find("dynasty", "golitsyn");
    REQUIRE(golitsyn != nullptr);
    const auto& house_names = campaign.world.dynasties().name;
    const auto named_house = std::ranges::find(house_names, golitsyn->id);
    REQUIRE(named_house != house_names.end());
    const sim::DynastyId dynasty(static_cast<sim::DynastyId::value_type>(named_house - house_names.begin()));
    const auto named_head = campaign.world.dynasties().head[dynasty.index()];

    CHECK(game::campaign_house_name(definition, campaign.world, dynasty, loc) == "Голицыны");
    CHECK(game::campaign_house_name(definition, campaign.world, dynasty, loc, true) == "Голицыных");
    CHECK(game::campaign_person_name(definition, campaign.world, named_head, loc) ==
          "Матвей Иванович Голицын");
    CHECK(game::campaign_house_name(definition, campaign.world, {}, loc).empty());
    CHECK(game::campaign_person_name(definition, campaign.world, sim::CharacterId{0xFFFFFFFEU}, loc).empty());

    {
        auto archived_roster = campaign.world;
        REQUIRE(archived_roster.die(named_head, sim::CauseOfDeath::Illness));
        CHECK(game::campaign_person_name(definition, archived_roster, named_head, loc) ==
              "Матвей Иванович Голицын");
    }

    const auto* founding = session.founding_rules();
    REQUIRE(founding != nullptr);
    auto world = campaign.world;
    const auto custom_house = world.create_dynasty(founding->custom_name);
    REQUIRE(custom_house.valid());
    const auto* ivan = definition.registry->find("given_name", "ivan");
    const auto* petr = definition.registry->find("given_name", "petr");
    REQUIRE(ivan != nullptr);
    REQUIRE(petr != nullptr);
    sim::CharacterInit founder;
    founder.dynasty = custom_house;
    founder.name = ivan->id;
    founder.birth_date = sim::Date::from_ymd(1673, 1, 1);
    const auto founder_id = world.create_character(founder);
    REQUIRE(world.set_dynasty_head(custom_house, founder_id));
    sim::CharacterInit son;
    son.dynasty = custom_house;
    son.name = petr->id;
    son.birth_date = sim::Date::from_ymd(1697, 1, 1);
    son.father = founder_id;
    const auto son_id = world.create_character(son);
    REQUIRE(son_id.valid());
    const auto* anna = definition.registry->find("given_name", "anna");
    REQUIRE(anna != nullptr);
    sim::CharacterInit daughter = son;
    daughter.name = anna->id;
    daughter.sex = sim::Sex::Female;
    daughter.birth_date = sim::Date::from_ymd(1699, 1, 1);
    const auto daughter_id = world.create_character(daughter);
    REQUIRE(daughter_id.valid());
    sim::game::Setup setup;
    setup.scenario_key = "m1";
    setup.start_date = world.today();
    setup.player = custom_house;
    setup.flags = sim::game::kGameFounded;
    setup.custom = {"Соколин", "Соколиных", {}};

    const auto check_founder_views = [&](const sim::World& snapshot,
                                         std::string_view full_name,
                                         std::string_view patronymic) {
        const auto card = game::character_snapshot(loc,
                                                   snapshot,
                                                   founder_id,
                                                   session.traits.get(),
                                                   session.demography,
                                                   session.marriage_rules.get(),
                                                   &session.succession,
                                                   nullptr,
                                                   &definition);
        CHECK(card.given_name == "Иван");
        CHECK(card.patronymic == patronymic);
        CHECK(card.surname == "Соколин");
        const bool archived = snapshot.is_archived(founder_id);
        CHECK(card.archived == archived);

        const auto tree = game::family_tree_snapshot(
            loc, snapshot, founder_id, session.marriage_rules.get(), &session.succession, &definition);
        const auto node = std::ranges::find(tree.people, card.character_id, &ui::FamilyPerson::id);
        REQUIRE(node != tree.people.end());
        CHECK(node->full_name == full_name);
        CHECK(node->archived == archived);

        const auto chronicle = game::build_chronicle(loc, snapshot, custom_house, {}, nullptr, &definition);
        const auto kind = archived ? sim::ChronicleKind::Death : sim::ChronicleKind::HeadChanged;
        const auto row = std::ranges::find_if(chronicle, [&](const game::ChronicleViewRow& item) {
            const auto subject = archived ? item.entry.a : item.entry.b;
            return item.entry.kind == kind && subject == founder_id;
        });
        REQUIRE(row != chronicle.end());
        const auto suffix = archived ? " больше нет в живых." : " возглавляет род.";
        CHECK(row->text == std::string(full_name) + suffix);
    };

    const auto check_surname = [&](std::string surname, std::string genitive, std::string_view expected) {
        auto copy = world;
        auto settings = setup;
        settings.custom.surname = std::move(surname);
        settings.custom.house_genitive = std::move(genitive);
        REQUIRE(copy.create_game(settings, sim::game::Goal::Survive));
        CHECK(game::campaign_person_name(definition, copy, daughter_id, loc) == expected);
    };
    check_surname("Петровский", "Петровских", "Анна Ивановна Петровская");
    check_surname("Шах", "Шахов", "Анна Ивановна Шах");
    check_surname("Грин", "Грин", "Анна Ивановна Грин");
    auto previous = world;
    REQUIRE(previous.create_game(setup, sim::game::Goal::Survive));
    CHECK(game::campaign_person_name(definition, previous, founder_id, loc) == "Иван Соколин");
    const auto old_save = sim::deserialize_save(sim::serialize_save(previous), session.religion_rules.get());
    REQUIRE_MESSAGE(old_save.has_value(), (old_save.has_value() ? "" : old_save.error().message));
    CHECK_FALSE(old_save.value().world.game().setup.founder_father_name.valid());
    check_founder_views(old_save.value().world, "Иван Соколин", "");
    setup.founder = founder_id;
    setup.founder_father_name = petr->id;
    REQUIRE(world.create_game(setup, sim::game::Goal::Survive));
    CHECK(game::campaign_house_name(definition, world, custom_house, loc) == "Соколин");
    CHECK(game::campaign_house_name(definition, world, custom_house, loc, true) == "Соколиных");
    CHECK(game::campaign_person_name(definition, world, founder_id, loc) == "Иван Петрович Соколин");
    REQUIRE(world.record_chronicle_note(
        custom_house, founder_id, {}, static_cast<std::int32_t>(sim::CommandType::FoundDynasty)));
    check_founder_views(world, "Иван Петрович Соколин", "Петрович");
    REQUIRE(world.die(founder_id, sim::CauseOfDeath::Illness));
    const auto restored = sim::deserialize_save(sim::serialize_save(world), session.religion_rules.get());
    REQUIRE_MESSAGE(restored.has_value(), (restored.has_value() ? "" : restored.error().message));
    const auto& archive = restored.value().world;
    CHECK(archive.game().setup.founder_father_name == petr->id);
    REQUIRE(archive.is_archived(founder_id));
    CHECK(game::campaign_person_name(definition, archive, founder_id, loc) == "Иван Петрович Соколин");
    CHECK(game::campaign_person_name(definition, archive, son_id, loc) == "Пётр Иванович Соколин");
    const auto daughter_card = game::character_snapshot(loc,
                                                        archive,
                                                        daughter_id,
                                                        session.traits.get(),
                                                        session.demography,
                                                        session.marriage_rules.get(),
                                                        &session.succession,
                                                        nullptr,
                                                        &definition);
    CHECK(daughter_card.surname == "Соколина");
    CHECK(game::campaign_person_name(definition, archive, daughter_id, loc) == "Анна Ивановна Соколина");
    const auto entries = game::build_chronicle(loc, archive, custom_house, {}, nullptr, &definition);
    CHECK(std::ranges::any_of(
        entries, [](const auto& entry) { return entry.text == "Иван Петрович Соколин основал новый род."; }));
    check_founder_views(archive, "Иван Петрович Соколин", "Петрович");
}

TEST_CASE("Campaign portraits are unique for all 103 opening identities and match house selection") {
    using namespace pat;
    const std::filesystem::path data_root(PATRIARCH_DATA_DIR);
    const data::DirectorySource source(data_root);
    const auto strings = loc::load_localization(source);
    REQUIRE(strings.ok());
    const auto prepared = content::prepare_campaign(data_root, 7, std::nullopt, nullptr);
    REQUIRE(prepared.has_value());
    const auto& campaign = prepared.value();
    REQUIRE(campaign.definition != nullptr);
    const auto& definition = *campaign.definition;
    const auto& world = campaign.world;
    const auto hash = world.compute_hash();
    const auto rng = world.rng().save();
    core::ByteWriter before;
    world.save_state(before);
    const game::CharacterPortraitIndex portraits(world, &definition);
    std::set<std::string> files;
    REQUIRE(world.living().size() == 103);
    for (const auto person : world.living()) {
        const auto& file = portraits.file(person);
        CAPTURE(person.value());
        CAPTURE(file);
        REQUIRE_FALSE(file.empty());
        CHECK(files.insert(file).second);
        CHECK(std::filesystem::is_regular_file(std::filesystem::path(PATRIARCH_ASSETS_DIR) /
                                               "ui/patriarch/art" / file));
    }
    CHECK(files.size() == 103);
    const auto menu = game::menu_new_game_from_scenario(definition, world, strings.localizer);
    for (const auto& house : menu.houses) {
        const auto person = std::ranges::find_if(world.living(), [&](sim::CharacterId id) {
            return game::campaign_person_name(definition, world, id, strings.localizer) == house.head;
        });
        REQUIRE(person != world.living().end());
        CHECK(house.portrait == portraits.file(*person));
        const auto card = game::character_snapshot(strings.localizer,
                                                   world,
                                                   *person,
                                                   nullptr,
                                                   sim::kDefaultDemography,
                                                   nullptr,
                                                   nullptr,
                                                   nullptr,
                                                   &definition);
        CHECK(card.portrait_file == house.portrait);
    }
    // Query order is a presentation choice, not an input to portrait assignment.
    for (auto it = world.living().rbegin(); it != world.living().rend(); ++it)
        CHECK(files.contains(portraits.file(*it)));
    CHECK(world.compute_hash() == hash);
    CHECK(world.rng().save() == rng);
    core::ByteWriter after;
    world.save_state(after);
    CHECK(before.data() == after.data());

    auto changed = world;
    const auto deceased = world.living().front();
    REQUIRE(changed.die(deceased, sim::CauseOfDeath::Illness));
    sim::CharacterInit child;
    child.dynasty = changed.characters().dynasty[deceased.index()];
    child.birth_date = changed.today();
    child.portrait = 1;
    const auto newborn = changed.create_character(child);
    REQUIRE(newborn.valid());
    const game::CharacterPortraitIndex updated(changed, &definition);
    for (const auto person : world.living())
        CHECK(updated.file(person) == portraits.file(person));
    CHECK_FALSE(updated.file(newborn).empty());
    core::ByteWriter saved;
    changed.save_state(saved);
    core::ByteReader input(saved.data());
    const auto loaded = sim::World::load_state(input);
    REQUIRE(loaded.has_value());
    const game::CharacterPortraitIndex restored(loaded.value(), &definition);
    for (const auto person : world.living())
        CHECK(restored.file(person) == portraits.file(person));
    CHECK(restored.file(newborn) == updated.file(newborn));
}

TEST_CASE("Campaign portrait filenames cover every sex and life stage without padded ordinals") {
    using namespace pat;
    const auto today = sim::Date::from_ymd(1703, 1, 1);
    sim::World world(today, 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(core::StringId(0));
    const int ages[] = {0, 7, 16, 51, 66};
    const char* stages[] = {"child", "adolescent", "prime", "mature", "elder"};
    const int counts[] = {8, 8, 50, 8, 8};
    std::vector<std::pair<sim::CharacterId, std::string>> expected;
    for (const auto sex : {sim::Sex::Male, sim::Sex::Female}) {
        for (int stage = 0; stage < 5; ++stage) {
            sim::CharacterInit person;
            person.dynasty = house;
            person.sex = sex;
            person.birth_date = sim::Date::from_ymd(1703 - ages[stage], 1, 1);
            person.portrait = 1;
            const std::string prefix =
                std::string("portraits/") + (sex == sim::Sex::Male ? "m_" : "f_") + stages[stage] + "_";
            expected.emplace_back(world.create_character(person), prefix + "0.jpg");
            for (int ordinal = 0; ordinal < counts[stage]; ++ordinal) {
                const auto file = prefix + std::to_string(ordinal) + ".jpg";
                CAPTURE(file);
                CHECK(std::filesystem::is_regular_file(std::filesystem::path(PATRIARCH_ASSETS_DIR) /
                                                       "ui/patriarch/art" / file));
            }
        }
    }
    const game::CharacterPortraitIndex portraits(world);
    for (const auto& [person, file] : expected)
        CHECK(portraits.file(person) == file);
    CHECK(portraits.file({}).empty());
    CHECK(portraits.file(sim::CharacterId(999999)).empty());
}

TEST_CASE("Campaign portraits reserve distinct destination blocks when starting cohorts age together") {
    using namespace pat;
    const auto start = sim::Date::from_ymd(1703, 1, 1);
    sim::World world(start, 7);
    REQUIRE(world.enable_dynasty_mode());
    const auto house = world.create_dynasty(core::StringId(0));
    constexpr std::array ages{6, 15, 20, 50, 55, 65, 70};
    std::vector<sim::CharacterId> people;
    for (const auto sex : {sim::Sex::Male, sim::Sex::Female}) {
        for (const int age : ages) {
            sim::CharacterInit person;
            person.dynasty = house;
            person.sex = sex;
            person.birth_date = sim::Date::from_ymd(1703 - age, 1, 1);
            person.portrait = 1;
            people.push_back(world.create_character(person));
            REQUIRE(people.back().valid());
        }
    }
    const game::CharacterPortraitIndex opening(world);
    constexpr std::array initial_files{
        "child_0", "adolescent_0", "prime_0", "prime_1", "mature_0", "mature_1", "elder_0"};
    constexpr std::array aged_files{
        "prime_3", "prime_2", "prime_0", "mature_3", "mature_0", "elder_2", "elder_0"};
    // Calendar advancement changes age only; no demography system or random process is run.
    const auto later = sim::Date::from_ymd(1713, 1, 1);
    while (world.today() < later)
        (void)world.advance_day();
    const game::CharacterPortraitIndex aged(world);
    std::set<std::string> assigned;
    for (std::size_t sex = 0; sex < 2; ++sex) {
        const auto prefix = std::string("portraits/") + (sex == 0 ? "m_" : "f_");
        for (std::size_t cohort = 0; cohort < ages.size(); ++cohort) {
            const auto person = people[sex * ages.size() + cohort];
            CHECK(opening.file(person) == prefix + initial_files[cohort] + ".jpg");
            CHECK(aged.file(person) == prefix + aged_files[cohort] + ".jpg");
            CHECK(assigned.insert(aged.file(person)).second);
        }
    }
    // All three younger starting cohorts now share prime, while mature and elder also merge.
    // Their independent zero ordinals must not collide while their reserved blocks fit the pool.
    CHECK(assigned.size() == people.size());
    REQUIRE(world.die(people[6], sim::CauseOfDeath::Illness));
    for (const auto sex : {sim::Sex::Male, sim::Sex::Female}) {
        sim::CharacterInit child;
        child.dynasty = house;
        child.sex = sex;
        child.birth_date = world.today();
        child.portrait = 1;
        people.push_back(world.create_character(child));
        REQUIRE(people.back().valid());
    }
    const game::CharacterPortraitIndex changed(world);
    for (std::size_t i = 0; i < 2 * ages.size(); ++i)
        CHECK(changed.file(people[i]) == aged.file(people[i]));
    CHECK(changed.file(people[14]) == "portraits/m_child_1.jpg");
    CHECK(changed.file(people[15]) == "portraits/f_child_1.jpg");
    core::ByteWriter saved;
    world.save_state(saved);
    core::ByteReader input(saved.data());
    const auto loaded = sim::World::load_state(input);
    REQUIRE(loaded.has_value());
    const game::CharacterPortraitIndex restored(loaded.value());
    for (const auto person : people)
        CHECK(restored.file(person) == changed.file(person));
}
