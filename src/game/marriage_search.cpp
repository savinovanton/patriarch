#include "pat/game/marriage_search.hpp"

#include "pat/content/dynasty_scenario.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/world.hpp"

namespace pat::game {

sim::CharacterId solitary_founder(const sim::World& world) {
    const auto& setup = world.game().setup;
    const auto founder = setup.founder;
    if (!world.dynasty_mode() || !setup.present || setup.scenario_key != content::kCampaignKey ||
        !sim::game::founded_house(world) || !world.exists(setup.player) || !world.is_alive(founder) ||
        world.characters().dynasty[founder.index()] != setup.player ||
        world.characters().spouse[founder.index()].valid())
        return {};
    const auto members = world.members_of(setup.player);
    return members.size() == 1 && members.front() == founder ? founder : sim::CharacterId{};
}

bool can_search_marriage(const sim::World& world, const sim::MarriageRules& rules, sim::CharacterId person) {
    const auto actor = sim::game::player_dynasty(world);
    return world.game().setup.scenario_key != content::kSuccessionScenarioKey && world.dynasty_mode() &&
           actor.valid() && world.is_alive(person) && world.characters().dynasty[person.index()] == actor &&
           sim::can_seek_betrothal(world, rules, person) &&
           sim::can_start_marriage_envoy(world, rules, actor).empty();
}

ui::CandidateListView marriage_search(const loc::Localizer& loc,
                                      const sim::World& world,
                                      const sim::MarriageRules& rules,
                                      ui::FamilyId member,
                                      const ui::MarriageFilters& filters,
                                      const sim::FaithPolicy* faith,
                                      const sim::CandidateDisplayNames* display_names) {
    const sim::CharacterId person(member.value());
    if (!can_search_marriage(world, rules, person)) {
        return {};
    }
    sim::CandidateQuery query;
    query.member = person;
    query.as_betrothal = true;
    query.text = filters.search;
    query.faith = filters.faith;
    query.faith_policy = faith;
    query.display_names = display_names;
    switch (filters.availability) {
        case ui::MarriageAvailability::All:
            query.availability = sim::CandidateAvailability::All;
            break;
        case ui::MarriageAvailability::Available:
            query.availability = sim::CandidateAvailability::Available;
            break;
        case ui::MarriageAvailability::Unavailable:
            query.availability = sim::CandidateAvailability::Unavailable;
            break;
    }
    switch (filters.order) {
        case ui::MarriageOrder::Benefit:
            query.sort = sim::CandidateSort::MatchValue;
            break;
        case ui::MarriageOrder::Relations:
            query.sort = sim::CandidateSort::Relation;
            break;
        case ui::MarriageOrder::Age:
            query.sort = sim::CandidateSort::Age;
            query.ascending = true;
            break;
    }
    return candidate_list_view(loc, world, rules, query);
}

}  // namespace pat::game
