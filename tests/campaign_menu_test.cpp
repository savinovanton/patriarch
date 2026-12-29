#include "pat/content/campaign.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/game/campaign_menu.hpp"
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
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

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
