#include "pat/game/family_tree.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/game/campaign_menu.hpp"
#include "pat/game/marriage_search.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/kinship.hpp"
#include "pat/sim/marriage_envoy.hpp"

#include <cstdint>
#include <utility>

namespace pat::game {

namespace {

ui::FamilyHeirMatch heir_match(const loc::Localizer& loc,
                               const sim::World& world,
                               sim::DynastyId house,
                               sim::CharacterId heir,
                               const sim::MarriageRules* marriage,
                               const content::ScenarioDefinition* campaign) {
    if (!sim::game::is_player(world, house) || !world.is_alive(heir) ||
        world.characters().dynasty[heir.index()] != house) {
        return {};
    }
    if (const auto* row = world.family_negotiation_of(heir)) {
        const bool sent = row->initiator == house;
        const auto other = sent ? sim::family::negotiation_responder(*row) : row->initiator;
        return {sent ? ui::FamilyMatchState::Outgoing : ui::FamilyMatchState::Incoming,
                campaign ? campaign_house_name(*campaign, world, other, loc)
                         : house_display_name(loc, world, other)};
    }
    const auto& rules =
        marriage ? *marriage : *content::succession_marriage_rules(world.game().setup.scenario_key);
    if (can_search_marriage(world, rules, heir)) {
        return {ui::FamilyMatchState::Available, {}};
    }
    return {};
}

sim::CharacterId default_focus(const sim::World& world) {
    const sim::DynastyId player = world.game().setup.player;
    if (world.exists(player)) {
        const auto head = world.dynasties().head[player.index()];
        if (world.exists(head)) {
            return head;
        }
        if (content::is_succession_scenario(world.game().setup.scenario_key)) {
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

ui::FamilyTreeSnapshot family_tree_snapshot(const loc::Localizer& loc,
                                            const sim::World& world,
                                            sim::CharacterId focus,
                                            const sim::MarriageRules* marriage,
                                            const sim::SuccessionRules* succession_rules,
                                            const content::ScenarioDefinition* campaign) {
    ui::FamilyTreeSnapshot out;
    if (!world.exists(focus)) {
        focus = default_focus(world);
    }
    if (!world.exists(focus)) {
        return out;
    }
    const auto& t = world.characters();
    const sim::DynastyId house = t.dynasty[focus.index()];
    out.house =
        campaign ? campaign_house_name(*campaign, world, house, loc) : house_display_name(loc, world, house);
    out.focus = family_id(world, focus);
    if (world.exists(house)) {
        out.standing = loc.format(
            "ui.family_tree.standing_values",
            {loc::Arg("prestige", format_decimal(loc, world.dynasties().prestige[house.index()].to_int(), 0)),
             loc::Arg("influence", format_decimal(loc, world.influence_x100(house), 2))});
        out.head = family_id(world, world.dynasties().head[house.index()]);
        const auto heir = dynasty_heir(world, house, succession_rules);
        out.heir = family_id(world, heir);
        out.heir_match = heir_match(loc, world, house, heir, marriage, campaign);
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
        const auto existing = family_id(world, id);
        return existing.valid() && included[id.index()] != 0 ? existing : ui::FamilyId{};
    };
    for (std::size_t i = 0; i < included.size(); ++i) {
        if (included[i] == 0) {
            continue;
        }
        const sim::CharacterId id(static_cast<std::uint32_t>(i));
        ui::FamilyPerson person;
        person.id = family_id(world, id);
        person.father = visible_id(t.father[i]);
        person.mother = visible_id(t.mother[i]);
        person.spouse = visible_id(t.spouse[i]);
        for (const auto former : t.ex_spouses[i]) {
            if (const auto spouse = visible_id(former); spouse.valid()) {
                person.former_spouses.push_back(spouse);
            }
        }
        person.full_name =
            campaign ? campaign_person_name(*campaign, world, id, loc) : character_display_name(world, id);
        person.name = person.full_name.substr(0, person.full_name.find(' '));
        person.birth_year = t.birth_date[i].ymd().year;
        person.archived = world.is_archived(id);
        person.death_year = person.archived ? t.death_date[i].ymd().year : 0;
        person.age = age_in_years(t.birth_date[i], person.archived ? t.death_date[i] : world.today());
        person.female = t.sex[i] == sim::Sex::Female;
        person.member = house.valid() ? t.dynasty[i] == house : id == focus;
        person.envoy_sent = world.family_negotiation_of(id) != nullptr;
        out.people.push_back(std::move(person));
    }
    return out;
}

}  // namespace pat::game
