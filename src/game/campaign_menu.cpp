#include "pat/game/campaign_menu.hpp"

#include "pat/content/army_content.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/content/session_assembly.hpp"
#include "pat/game/campaign_labels.hpp"
#include "pat/game/event_text.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/ai/text.hpp"
#include "pat/sim/economy/types.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/succession.hpp"
#include "pat/ui/menu.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace pat::game {
namespace detail {

std::string_view portrait_file(const sim::NamePools& names, std::uint16_t id) {
    const auto portrait = std::ranges::find(names.portraits, id, &sim::PortraitEntry::id);
    if (portrait == names.portraits.end()) {
        return {};
    }
    if (portrait->stage == sim::LifeStage::Prime) {
        return portrait->sex == sim::Sex::Male ? "portrait_ivan_golitsyn.jpg"
                                               : "portrait_sofya_dolgorukova.jpg";
    }
    if (portrait->sex == sim::Sex::Male &&
        (portrait->stage == sim::LifeStage::Mature || portrait->stage == sim::LifeStage::Elder)) {
        return "portrait_head_of_dynasty.jpg";
    }
    return {};
}

}  // namespace detail

namespace {

using loc::Arg;
using sim::events::Scope;
using sim::events::ScopeKind;

const sim::game::CustomTexts* custom_house(const sim::World& world, sim::DynastyId dynasty) {
    return dynasty == sim::game::player_dynasty(world) ? sim::game::custom_texts(world) : nullptr;
}

ui::MenuHouse house_card(const content::ScenarioDefinition& scenario,
                         const content::ScenarioHouse& definition,
                         const sim::World& world,
                         sim::DynastyId id,
                         const loc::Localizer& loc) {
    const auto& houses = world.dynasties();
    const auto& people = world.characters();
    const auto index = id.index();
    const auto& rules = *scenario.people_rules;

    ui::MenuHouse card;
    card.id = definition.dynasty;
    card.name = campaign_house_name(scenario, world, id, loc);
    card.name_gen = campaign_house_name(scenario, world, id, loc, true);
    card.icon = "dynasty";
    if (definition.card) {
        card.line = loc.format(definition.card->blurb_key);
        if (definition.card->badge_key) {
            card.badge = loc.format(*definition.card->badge_key);
        }
        if (definition.card->region_key) {
            card.region = loc.format(*definition.card->region_key);
        }
    }
    const auto head = houses.head[index];
    if (world.is_alive(head)) {
        card.head = campaign_person_name(scenario, world, head, loc);
        card.head_age = age_in_years(people.birth_date[head.index()], world.today());
        card.portrait = detail::portrait_file(rules.names, people.portrait[head.index()]);
    }
    card.members = static_cast<int>(std::ranges::count_if(
        world.living(), [&](sim::CharacterId person) { return people.dynasty[person.index()] == id; }));
    card.treasury = format_money(loc, world.treasury(sim::economy::AccountRef::of(id)));
    card.prestige = loc.format("ui.menu.campaign.prestige", {Arg("value", houses.prestige[index].to_int())});
    // A close family council has no winner yet. Show the lawful heir on the opening card
    // without designating them or deciding the dispute on behalf of the council.
    const auto succession = world.is_alive(head) ? sim::resolve_successor(world, rules.succession, id, head)
                                                 : sim::SuccessionResult{};
    const auto heir = succession.winner.valid() ? succession.winner : succession.lawful_heir;
    card.heir = heir.valid() ? campaign_person_name(scenario, world, heir, loc)
                             : loc.format("ui.menu.campaign.heir_unset");
    return card;
}

std::string_view goal_icon(sim::game::Goal goal) {
    switch (goal) {
        case sim::game::Goal::Survive:
            return "shield";
        case sim::game::Goal::Office:
            return "crown";
        case sim::game::Goal::Score:
            return "dynasty";
        case sim::game::Goal::Throne:
            return "sword";
        case sim::game::Goal::Sandbox:
            return "globe";
    }
    return {};
}

void add_province(std::vector<ui::MenuChoice>& choices,
                  const data::ContentRegistry& registry,
                  std::string_view key,
                  const loc::Localizer& loc) {
    const auto* province = registry.find("province", key);
    const auto* field = province ? province->object.body.find("name_key") : nullptr;
    if (const auto* label = field ? field->get_if<std::string>() : nullptr) {
        choices.push_back({std::string(key), loc.format(*label)});
    }
}

void add_start_region(ui::MenuNewGame& menu,
                      const content::ScenarioDefinition& definition,
                      const sim::World& world,
                      const loc::Localizer& loc) {
    if (definition.key != content::kCampaignKey || !world.economy_present()) {
        return;
    }
    // The opening region is the union of the four houses' estates, the capital and the
    // unclaimed districts. Background crown holdings can also be towns or rural provinces.
    const auto* army = content::scenario_army(definition);
    const auto& provinces = world.provinces();
    const auto& ids = definition.registry->ids();
    for (std::size_t i = 0; i < provinces.size(); ++i) {
        const auto name = provinces.name[i];
        if (!name.valid() || name.index() >= ids.size())
            continue;
        const auto key = ids.view(name);
        if (provinces.owner[i].valid() || (army && army->military.capital == key) ||
            std::ranges::find(definition.foundable_provinces, key) != definition.foundable_provinces.end()) {
            add_province(menu.districts, *definition.registry, key, loc);
        }
    }
    if (!menu.districts.empty()) {
        menu.start_region = loc.format("ui.menu.campaign.region.moscow");
        std::ranges::sort(menu.districts, {}, &ui::MenuChoice::label);
    }
}

void add_custom_options(ui::MenuNewGame& menu,
                        const content::ScenarioDefinition& definition,
                        const loc::Localizer& loc) {
    const auto& names = definition.people_rules->names;
    for (const auto& name : names.given_names) {
        if (name.sex == sim::Sex::Male) {
            menu.founder_names.push_back({name.id, loc.format(name.name_key)});
            menu.patronymics.push_back({name.id, loc.format(name.patronymic_son_key)});
        }
    }
    for (const auto& key : definition.foundable_provinces) {
        add_province(menu.provinces, *definition.registry, key, loc);
    }

    auto& defaults = menu.custom_defaults;
    defaults.surname = loc.format("ui.menu.placeholder.custom.surname");
    defaults.house_name = loc.format("ui.menu.placeholder.custom.house");
    defaults.motto = loc.format("ui.menu.placeholder.custom.motto");
    if (!menu.founder_names.empty()) {
        const auto ivan = std::ranges::find(menu.founder_names, "ivan", &ui::MenuChoice::id);
        defaults.name = ivan != menu.founder_names.end() ? ivan->id : menu.founder_names.front().id;
        const auto petr = std::ranges::find(menu.patronymics, "petr", &ui::MenuChoice::id);
        defaults.patronymic = petr != menu.patronymics.end() ? petr->id : menu.patronymics.front().id;
    }
    if (!menu.provinces.empty()) {
        defaults.province = menu.provinces.front().id;
    }
    const auto age = loc.format("ui.age.years", {Arg("n", sim::game::kFoundingAge)});
    menu.looks = {loc.format("ui.menu.campaign.founder.look", {Arg("age", age)})};
    menu.faiths = {loc.format("rel.faith.orthodox"), loc.format("rel.faith.old_believers")};
    menu.families = {loc.format("ui.menu.campaign.founder.family.alone"),
                     loc.format("ui.menu.campaign.founder.family.children")};
    menu.custom_treasury = format_money(loc, sim::game::kFoundingTreasuryKop);
    menu.custom_portrait = "portrait_ivan_golitsyn.jpg";
}

}  // namespace

ui::MenuNewGame menu_new_game_from_scenario(const content::ScenarioDefinition& definition,
                                            const sim::World& world,
                                            const loc::Localizer& loc) {
    ui::MenuNewGame menu;
    if (!definition.registry || !definition.people_rules) {
        return menu;
    }
    menu.start_date = format_date(loc, world.today());
    add_start_region(menu, definition, world, loc);
    const auto& names = world.dynasties().name;
    for (const auto& key : definition.playable) {
        const auto house = std::ranges::find(definition.houses, key, &content::ScenarioHouse::dynasty);
        if (house == definition.houses.end()) {
            continue;
        }
        const auto name = std::ranges::find(names, house->dynasty_name);
        if (name != names.end()) {
            const auto id = sim::DynastyId(static_cast<sim::DynastyId::value_type>(name - names.begin()));
            menu.houses.push_back(house_card(definition, *house, world, id, loc));
        }
    }
    for (const auto& preset : definition.goal_presets) {
        if (preset.key == definition.default_goal) {
            menu.default_goal = menu.goals.size();
        }
        const auto goal = content::resolve_goal_preset(preset);
        const auto icon = goal ? goal_icon(*goal) : std::string_view{};
        menu.goals.push_back({preset.key,
                              loc.format(preset.name_key),
                              loc.format(preset.desc_key),
                              std::string(icon),
                              preset.type});
    }

    using sim::ai::Difficulty;
    menu.ai_difficulty = static_cast<std::uint8_t>(Difficulty::Realistic);
    for (const auto difficulty : {Difficulty::Friendly, Difficulty::Realistic, Difficulty::Ruthless}) {
        menu.difficulties.push_back(loc.format(sim::ai::difficulty_key(difficulty)));
    }
    if (definition.custom_house) {
        add_custom_options(menu, definition, loc);
    }
    return menu;
}

std::string campaign_house_name(const content::ScenarioDefinition& definition,
                                const sim::World& world,
                                sim::DynastyId dynasty,
                                const loc::Localizer& loc,
                                bool genitive) {
    if (!world.exists(dynasty)) {
        return {};
    }
    if (const auto* custom = custom_house(world, dynasty)) {
        return genitive ? custom->house_genitive : custom->surname;
    }
    if (!definition.registry || !definition.people_rules) {
        return {};
    }
    const auto entity = event_entity(world,
                                     *definition.registry,
                                     definition.people_rules->names,
                                     Scope::make(ScopeKind::Dynasty, dynasty.value()));
    if (entity.name.empty() || !loc.resolves(entity.name)) {
        return {};
    }
    std::string name;
    if (genitive && loc.format_to(name, "ui.menu.campaign.house.genitive", {Arg("house", entity)}).ok()) {
        return name;
    }
    return loc.format(entity.name);
}

std::string campaign_person_name(const content::ScenarioDefinition& definition,
                                 const sim::World& world,
                                 sim::CharacterId person,
                                 const loc::Localizer& loc) {
    if (!world.exists(person)) {
        return {};
    }
    const auto& people = world.characters();
    const auto i = person.index();
    const auto dynasty = people.dynasty[i];
    const auto* custom = custom_house(world, dynasty);
    const auto surname =
        custom ? detail::founded_surname(*custom, people.sex[i] == sim::Sex::Female) : std::string{};
    if (!definition.registry || !definition.people_rules) {
        return surname;
    }
    const auto& registry = *definition.registry;
    const auto& names = definition.people_rules->names;
    auto entity = event_entity(world, registry, names, Scope::make(ScopeKind::Character, person.value()));
    const auto& setup = world.game().setup;
    if (custom && person == setup.founder && setup.founder_father_name.valid() &&
        setup.founder_father_name.index() < registry.ids().size()) {
        const auto father = registry.ids().view(setup.founder_father_name);
        entity.patronymic = sim::person_name_keys(names, {}, father, {}, people.sex[i]).patronymic;
    }
    if (entity.patronymic.empty() && world.exists(dynasty)) {
        // A roster can name the father without creating a character row for him.
        const auto house = std::ranges::find(definition.houses,
                                             world.dynasties().name[dynasty.index()],
                                             &content::ScenarioHouse::dynasty_name);
        const auto name_id = people.name[i];
        if (house != definition.houses.end() && name_id.valid() && name_id.index() < registry.ids().size()) {
            const auto given = registry.ids().view(name_id);
            const auto authored = std::ranges::find_if(house->people, [&](const auto& entry) {
                return entry.born == people.birth_date[i] && entry.sex == people.sex[i] &&
                       (entry.name.empty() || entry.name == given) && !entry.father_name.empty();
            });
            if (authored != house->people.end()) {
                entity.patronymic =
                    sim::person_name_keys(names, given, authored->father_name, house->dynasty, authored->sex)
                        .patronymic;
            }
        }
    }

    // The founded house's surname is player text, not a localization key.
    if (custom) {
        entity.surname = {};
    }
    std::string name;
    if ((!entity.first.empty() || !entity.patronymic.empty() || !entity.surname.empty()) &&
        !loc.format_to(name, "ui.menu.campaign.person", {Arg("person", entity)}).ok()) {
        name.clear();
    }
    if (custom) {
        if (!name.empty()) {
            name += ' ';
        }
        name += surname;
    }
    return name;
}

std::string custom_house_error(const ui::MenuCustomHouse& custom,
                               const content::SessionContent& session,
                               const loc::Localizer& loc) {
    const auto* rules = session.founding_rules();
    if (!rules || !rules->custom_name.valid() || !rules->birth.names) {
        return loc.format("ui.menu.campaign.founder.error.unavailable");
    }
    const sim::game::CustomTexts texts{custom.surname, custom.house_name, custom.motto};
    if (!sim::game::founding_texts_ok(texts, rules->reserved_names)) {
        return loc.format("ui.menu.campaign.founder.error.texts");
    }
    const auto male_name = [&](std::string_view key) {
        const auto* name = sim::find_given_name(*rules->birth.names, key);
        return name && name->sex == sim::Sex::Male;
    };
    if (!male_name(custom.name) || !male_name(custom.patronymic)) {
        return loc.format("ui.menu.campaign.founder.error.name");
    }
    if (custom.province.empty()) {
        return loc.format("ui.menu.campaign.founder.error.province");
    }
    if (custom.look < 0 || static_cast<std::size_t>(custom.look) >= rules->looks.size() ||
        custom.coat >= rules->coat_count || custom.faith < 0 || custom.faith > 1 || custom.family > 1) {
        return loc.format("ui.menu.campaign.founder.error.options");
    }
    return {};
}

}  // namespace pat::game
