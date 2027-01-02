#include "pat/core/string_interner.hpp"
#include "pat/game/army_view.hpp"
#include "pat/game/house_standing.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/traits.hpp"
#include "pat/ui/text.hpp"

#include <doctest/doctest.h>

#include "army_view_fixture.hpp"

namespace {
using namespace pat;
using namespace sim;
using namespace sim::army;

struct Scene : test::army::MovementFixture {
    core::StringInterner names;
    TraitCatalog traits;
    CharacterId commander;

    Scene() {
        CharacterInit init;
        init.dynasty = DynastyId(0);
        init.birth_date = Date::from_ymd(1670, 1, 1);
        init.name = names.intern("Ivan Petrov");
        init.skills = {core::Fixed32::from_int(9),
                       core::Fixed32::from_int(8),
                       core::Fixed32::from_ratio(27, 2),
                       core::Fixed32::from_int(6),
                       core::Fixed32::from_int(5)};
        init.traits[0] = 1;
        commander = world.create_character(init);
        REQUIRE(commander.valid());
        REQUIRE(world.assign_army_commander(id, commander));
        TraitDef trait;
        trait.id = 1;
        trait.key = "commander_test";
        trait.name_key = "ui.skill.economy";
        trait.desc_key = "ui.skill.learning";
        trait.skill_modifiers[static_cast<std::size_t>(Skill::Martial)] = core::Fixed32::from_int(4);
        traits.definitions.push_back(trait);
        world.add_honor(DynastyId(0), 120);
    }

    pat::game::ArmyContext context() const {
        auto ctx = test::army::view_context(*this);
        ctx.rules.traits = &traits;
        ctx.names.names = &names;
        return ctx;
    }
};
}  // namespace

TEST_CASE("Commander card shares character projection and actual battle martial without mutation") {
    Scene s;
    const auto ctx = s.context();
    const auto hash = s.world.compute_hash();
    const auto rng = s.world.rng().save();
    const auto view = pat::game::build_commander_view(ctx, s.id);
    REQUIRE(view);
    const auto person = pat::game::character_snapshot(test::ui_localizer(), s.world, s.commander, &s.traits);
    CHECK(view->name == "Ivan Petrov");
    CHECK(view->initials == ui::monogram(view->name));
    CHECK(view->subtitle ==
          test::ui_localizer().format(
              "ui.army.commander.subtitle",
              {loc::Arg("role", test::ui_localizer().format(person.role)),
               loc::Arg("age", test::ui_localizer().format("ui.age.years", {loc::Arg("n", person.age)}))}));
    CHECK(view->military == battle::commander_martial(s.world, s.commander));
    CHECK(view->military == 13);
    CHECK(view->military != person.skills[static_cast<std::size_t>(Skill::Martial)]);
    std::string skills;
    for (std::size_t i = 0; i < ui::kSkillCount; ++i) {
        if (i == static_cast<std::size_t>(Skill::Martial))
            continue;
        if (!skills.empty())
            skills += test::ui_localizer().format("ui.army.commander.separator");
        skills +=
            test::ui_localizer().format("ui.army.commander.skill",
                                        {loc::Arg("name", test::ui_localizer().format(ui::kSkillKeys[i])),
                                         loc::Arg("value", person.skills[i])});
    }
    CHECK(view->other_skills == skills);
    REQUIRE(person.traits.size() == 1);
    CHECK(view->traits == person.traits.front());
    const auto standing = pat::game::house_standing(test::ui_localizer(), s.world, DynastyId(0));
    CHECK(view->honor == test::ui_localizer().format(
                             "ui.army.commander.honor",
                             {loc::Arg("value", standing.honor), loc::Arg("rank", standing.honor_rank)}));
    CHECK(view->office == test::ui_localizer().format("ui.character.office.none"));
    CHECK(view->eligibility == test::ui_localizer().format("ui.army.commander.eligible"));
    CHECK(view->portrait.empty());
    CHECK(s.world.compute_hash() == hash);
    CHECK(s.world.rng().save() == rng);
}

TEST_CASE("Commander card uses the current regiment exception and live shared denials") {
    Scene s;
    s.world.set_character_skill(s.commander, Skill::Martial, core::Fixed32::from_int(0));
    const auto ctx = s.context();
    const auto view = pat::game::build_commander_view(ctx, s.id);
    REQUIRE(view);
    const auto* unit = s.world.find_army(s.id);
    REQUIRE(unit);
    const auto denials = check_commander(s.world,
                                         *s.config.army_rules,
                                         nullptr,
                                         {unit->owner_kind, unit->owner},
                                         s.commander,
                                         s.id,
                                         unit->tag);
    REQUIRE_FALSE(denials.empty());
    CHECK(view->eligibility == pat::game::army_denial(ctx, denials));
    CHECK(view->eligibility != test::ui_localizer().format("ui.army.commander.eligible"));
}

TEST_CASE("Commander card rejects unavailable and foreign units and missing commanders") {
    Scene s;
    CHECK_FALSE(pat::game::build_commander_view(s.context(), 999));
    auto invalid = s.context();
    invalid.viewer = {};
    CHECK_FALSE(pat::game::build_commander_view(invalid, s.id));
    auto unit = *s.world.find_army(s.id);
    REQUIRE(s.world.assign_army_commander(s.id, {}));
    CHECK_FALSE(pat::game::build_commander_view(s.context(), s.id));
    REQUIRE(s.world.remove_army(s.id));
    unit.commander = {};
    unit.owner = DynastyId(1);
    const auto foreign = s.world.create_army(unit);
    REQUIRE(foreign);
    CHECK_FALSE(pat::game::build_commander_view(s.context(), *foreign));
    REQUIRE(s.world.remove_army(*foreign));
    unit.owner_kind = OwnerKind::Crown;
    unit.owner = {};
    const auto crown = s.world.create_army(unit);
    REQUIRE(crown);
    CHECK_FALSE(pat::game::build_commander_view(s.context(), *crown));
}

TEST_CASE("Commander portrait uses the same identity artwork as the character card") {
    Scene s;
    s.world.set_character_portrait(s.commander, 1);
    const auto view = pat::game::build_commander_view(s.context(), s.id);
    REQUIRE(view);
    const auto person = pat::game::character_snapshot(test::ui_localizer(), s.world, s.commander);
    REQUIRE_FALSE(person.portrait_file.empty());
    CHECK(view->portrait == person.portrait_file);
}
