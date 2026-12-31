#include "pat/sim/game/founding.hpp"

#include <array>
#include <cstddef>

namespace pat::sim::game {

CharacterId create_founding_family(World& world,
                                   DynastyId dynasty,
                                   const cmd::FoundDynasty& command,
                                   const FoundingRules& rules) {
    constexpr int kEldestChildAge = 6;
    const auto& birth = rules.birth;
    const auto& names = *birth.names;
    const Date today = world.today();

    const auto create_person =
        [&](CharacterInit init, int age, std::size_t name, core::Pcg32& rng) -> CharacterId {
        if (name >= birth.given_name_ids.size() || !birth.given_name_ids[name].valid() ||
            !world.can_create_character()) {
            return {};
        }
        init.dynasty = dynasty;
        init.birth_date = anniversary_in_year(today, today.year() - age);
        if (!is_sane_date(init.birth_date)) {
            return {};
        }
        init.name = birth.given_name_ids[name];
        init.portrait = choose_portrait(names, rng, init.sex, life_stage(birth.rules, age));
        init.skills = inherit_skills(birth.rules, world.characters(), init.mother, init.father, rng);
        init.fertility = derived_fertility(birth.rules, age, init.health);
        init.piety = rules.opening_piety();
        return world.create_character(init);
    };

    CharacterInit founder_init;
    founder_init.traits = rules.looks[command.custom.look];
    const CharacterId founder =
        create_person(founder_init, kFoundingAge, command.founder_name, world.rng().stream("game.found", 0));
    if (!founder.valid() || !world.set_dynasty_head(dynasty, founder)) {
        return {};
    }
    if (command.family == 0) {
        return founder;
    }

    auto& wife_rng = world.rng().stream("game.found", 1);
    CharacterInit wife_init;
    wife_init.sex = Sex::Female;
    const auto wife_name = choose_given_name(names, wife_rng, NamingContext(wife_init.sex));
    const CharacterId wife = create_person(wife_init, 24, wife_name, wife_rng);
    if (!wife.valid() || !world.marry(founder, wife)) {
        return {};
    }

    family::Marriage marriage;
    marriage.groom = founder;
    marriage.bride = wife;
    marriage.groom_house = dynasty;
    marriage.bride_house = dynasty;
    marriage.wedding = anniversary_in_year(today, today.year() - kEldestChildAge - 1);
    if (!world.create_family_marriage(marriage)) {
        return {};
    }

    NamingContext son(Sex::Male);
    son.parent_name = names.given_names[command.founder_name].id;
    // The chosen father's name is available here without a character row for the grandfather.
    son.grandparent_name = names.given_names[command.father_name].id;
    NamingContext daughter(Sex::Female);
    daughter.parent_name = names.given_names[wife_name].id;
    const std::array child_names{son, daughter};
    constexpr std::array child_ages{kEldestChildAge, 3};
    for (std::size_t i = 0; i < child_names.size(); ++i) {
        auto& rng = world.rng().stream("game.found", i + 2);
        CharacterInit child;
        child.sex = child_names[i].sex;
        child.father = founder;
        child.mother = wife;
        const auto name = choose_given_name(names, rng, child_names[i]);
        if (!create_person(child, child_ages[i], name, rng).valid()) {
            return {};
        }
    }
    return founder;
}

}  // namespace pat::sim::game
