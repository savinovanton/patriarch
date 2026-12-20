#include "pat/game/succession_view.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/hud_view.hpp"
#include "pat/game/menu_save.hpp"
#include "pat/game/world_view.hpp"

#include <string>
#include <utility>

namespace pat::game {

std::string succession_house_name(const loc::Localizer& loc, sim::DynastyId dynasty) {
    if (const auto* house = content::succession_house(dynasty)) {
        return loc.format("dynasty." + std::string(house->key) + ".name");
    }
    return dynasty_name(dynasty);
}

std::string succession_holding_name(const loc::Localizer& loc, sim::ProvinceId province) {
    // The scenario creates one province per house in the same order as the dynasties.
    if (const auto* house = content::succession_house(sim::DynastyId(province.value()))) {
        return loc.format("province." + std::string(house->holding_key) + ".name");
    }
    return {};
}

ui::MenuNewGame succession_menu(const loc::Localizer& loc, const sim::World& world) {
    ui::MenuNewGame menu;
    menu.scenario_only = true;
    menu.start_date = format_date(loc, world.today());
    for (const auto& spec : content::kSuccessionHouses) {
        const auto house = spec.dynasty;
        const auto index = house.index();
        const auto head = world.dynasties().head[index];
        ui::MenuHouse row;
        row.id = spec.key;
        row.name = succession_house_name(loc, house);
        row.name_gen = clan_genitive(row.name);
        row.region = succession_holding_name(loc, sim::ProvinceId(house.value()));
        row.icon = "dynasty";
        row.head = character_display_name(world, head);
        row.line = row.head;
        row.head_age = age_in_years(world.characters().birth_date[head.index()], world.today());
        row.treasury = loc.format("ui.menu.load.unknown");
        row.prestige = std::to_string(world.dynasties().honor[index]);
        row.portrait = "portrait_head_of_dynasty.jpg";
        row.heir = loc.format("ui.alpha.menu.heir_unset");
        for (const auto id : world.living()) {
            if (world.characters().dynasty[id.index()] == house) {
                ++row.members;
            }
        }
        menu.houses.push_back(std::move(row));
    }
    return menu;
}

ui::HudSnapshot succession_hud(const loc::Localizer& loc, const sim::World& world) {
    auto hud = ui::make_test_hud();
    const auto house = viewpoint_dynasty(world);
    hud.house = clan_genitive(succession_house_name(loc, house));
    hud.holdings.clear();
    hud.alerts.clear();
    hud.influence_history.clear();
    hud.grain = {};
    for (auto& resource : hud.resources) {
        resource.ready = false;
    }
    return hud;
}

}  // namespace pat::game
