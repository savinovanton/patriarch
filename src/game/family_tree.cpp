#include "pat/game/family_tree.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/succession_view.hpp"
#include "pat/sim/kinship.hpp"

#include <cstdint>
#include <utility>

namespace pat::game {

namespace {

ui::FamilyId family_id(const sim::World& world, sim::CharacterId id) {
    return world.exists(id) ? ui::FamilyId(id.value()) : ui::FamilyId{};
}

sim::CharacterId default_focus(const sim::World& world) {
    const sim::DynastyId player = world.game().setup.player;
    if (world.exists(player)) {
        const auto head = world.dynasties().head[player.index()];
        if (world.exists(head)) {
            return head;
        }
        if (world.game().setup.scenario_key == content::kSuccessionScenarioKey) {
            // A vacant headship or a dispute still belongs to the player's family.
            const auto& people = world.characters();
            for (const auto id : world.living()) {
                if (people.dynasty[id.index()] == player) {
                    return id;
                }
            }
            for (std::size_t i = 0; i < people.ids.capacity(); ++i) {
                const sim::CharacterId id(static_cast<std::uint32_t>(i));
                if (world.is_archived(id) && people.dynasty[i] == player) {
                    return id;
                }
            }
            return {};
        }
    }
    // Observer scenarios have no player. Prefer a living house head to a deceased founder.
    for (const auto head : world.dynasties().head) {
        if (world.is_alive(head)) {
            return head;
        }
    }
    sim::CharacterId first;
    const auto& t = world.characters();
    for (std::size_t i = 0; i < t.ids.capacity(); ++i) {
        const sim::CharacterId id(static_cast<std::uint32_t>(i));
        if (!world.exists(id)) {
            continue;
        }
        if (!first.valid()) {
            first = id;
        }
        if (world.exists(t.father[i]) || world.exists(t.mother[i]) || world.exists(t.spouse[i]) ||
            sim::kin::child_count(world, id) > 0) {
            return id;
        }
    }
    return first;
}

}  // namespace

ui::FamilyTreeSnapshot
family_tree_snapshot(const loc::Localizer& loc, const sim::World& world, sim::CharacterId focus) {
    ui::FamilyTreeSnapshot out;
    if (!world.exists(focus)) {
        focus = default_focus(world);
    }
    if (!world.exists(focus)) {
        return out;
    }
    const auto& t = world.characters();
    const sim::DynastyId house = t.dynasty[focus.index()];
    out.house = world.game().setup.scenario_key == content::kSuccessionScenarioKey
                    ? succession_house_name(loc, house)
                    : dynasty_name(house);
    out.focus = family_id(world, focus);
    if (world.exists(house)) {
        out.head = family_id(world, world.dynasties().head[house.index()]);
        out.heir = family_id(world, dynasty_heir(world, house));
    }

    std::vector<std::uint8_t> included(t.ids.capacity(), 0);
    std::vector<sim::CharacterId> members;
    for (std::size_t i = 0; i < t.ids.capacity(); ++i) {
        const sim::CharacterId id(static_cast<std::uint32_t>(i));
        if (world.exists(id) && (id == focus || (house.valid() && t.dynasty[i] == house))) {
            members.push_back(id);
        }
    }
    const auto include = [&](sim::CharacterId id) {
        if (world.exists(id)) {
            included[id.index()] = 1;
        }
    };
    for (const auto id : members) {
        include(id);
        const auto i = id.index();
        include(t.father[i]);
        include(t.mother[i]);
        include(t.spouse[i]);
        for (const auto spouse : t.ex_spouses[i]) {
            include(spouse);
        }
        for (const auto child : sim::kin::children_of(world, id)) {
            include(child);
        }
    }
    const auto visible_id = [&](sim::CharacterId id) {
        return world.exists(id) && included[id.index()] != 0 ? ui::FamilyId(id.value()) : ui::FamilyId{};
    };
    for (std::size_t i = 0; i < included.size(); ++i) {
        if (included[i] == 0) {
            continue;
        }
        const sim::CharacterId id(static_cast<std::uint32_t>(i));
        ui::FamilyPerson person;
        person.id = ui::FamilyId(id.value());
        person.father = visible_id(t.father[i]);
        person.mother = visible_id(t.mother[i]);
        person.spouse = visible_id(t.spouse[i]);
        for (const auto former : t.ex_spouses[i]) {
            if (const auto spouse = visible_id(former); spouse.valid()) {
                person.former_spouses.push_back(spouse);
            }
        }
        person.full_name = character_display_name(world, id);
        person.name = person.full_name.substr(0, person.full_name.find(' '));
        person.birth_year = t.birth_date[i].ymd().year;
        person.archived = world.is_archived(id);
        person.death_year = person.archived ? t.death_date[i].ymd().year : 0;
        person.age = age_in_years(t.birth_date[i], person.archived ? t.death_date[i] : world.today());
        person.female = t.sex[i] == sim::Sex::Female;
        person.member = house.valid() ? t.dynasty[i] == house : id == focus;
        out.people.push_back(std::move(person));
    }
    return out;
}

}  // namespace pat::game
