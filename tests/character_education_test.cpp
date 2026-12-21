#include "pat/game/character_education.hpp"
#include "pat/game/world_view.hpp"

#include <doctest/doctest.h>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat;

struct EducationFamily {
    sim::World world{sim::Date::from_ymd(1712, 6, 1), 31};
    sim::DynastyId house;
    sim::DynastyId other;

    EducationFamily() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(core::StringId(0));
        other = world.create_dynasty(core::StringId(1));
        REQUIRE(world.set_dynasty_head(house, person(house, 1660)));
        REQUIRE(world.set_dynasty_head(other, person(other, 1660)));
        test::start_game(world, house);
    }

    sim::CharacterId person(sim::DynastyId dynasty, int year, int day = 1) {
        sim::CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = sim::Date::from_ymd(year, 6, day);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    ui::CharacterEducation snapshot(sim::CharacterId child) const {
        return game::character_education(test::ui_localizer(), world, child);
    }
};

}  // namespace

TEST_CASE("education bridge presents the current focus, progress and eligible tutors") {
    EducationFamily f;
    const auto child = f.person(f.house, 1710);
    const auto minor = f.person(f.house, 1705);
    const auto assigned = f.person(f.other, 1680);
    const auto alternative = f.person(f.house, 1690);
    const auto unrelated = f.person(f.other, 1690);
    const auto deceased = f.person(f.house, 1680);
    REQUIRE(f.world.die(deceased, sim::CauseOfDeath::Illness));

    const auto initial = f.snapshot(child);
    REQUIRE(initial.available);
    CHECK(initial.focus == 0);
    CHECK(initial.level == 0);
    CHECK_FALSE(initial.tutor.valid());

    constexpr std::uint8_t learning = static_cast<std::uint8_t>(sim::Skill::Learning) + 1;
    const auto assigned_id = game::family_id(f.world, assigned);
    REQUIRE(f.world.set_character_education(child, {learning, assigned, 38}));

    const auto current = f.snapshot(child);
    REQUIRE(current.available);
    CHECK(current.focus == learning);
    CHECK(current.level == 38);
    CHECK(current.tutor == assigned_id);
    CHECK(current.summary.find("38") != std::string::npos);
    REQUIRE(current.explanation.terms.size() == 3);
    CHECK(current.explanation.terms[2].value == game::character_display_name(f.world, assigned));

    REQUIRE(current.tutors.size() == 3);
    CHECK(current.tutors[0].id == game::family_id(f.world, f.world.dynasties().head[f.house.index()]));
    CHECK(current.tutors[1].id == assigned_id);
    const auto alternative_id = game::family_id(f.world, alternative);
    CHECK(current.tutors[2].id == alternative_id);

    CHECK_FALSE(game::education_command(f.world, child, learning, game::family_id(f.world, minor)));
    CHECK_FALSE(game::education_command(f.world, child, learning, game::family_id(f.world, deceased)));
    CHECK_FALSE(game::education_command(f.world, child, learning, game::family_id(f.world, unrelated)));
    CHECK(game::education_command(f.world, child, learning, assigned_id).has_value());

    const auto retutor = game::education_command(f.world, child, learning, alternative_id);
    REQUIRE(retutor.has_value());
    CHECK(retutor->actor == f.house);
    CHECK(f.snapshot(child).tutor == assigned_id);
    sim::apply(f.world, *retutor);
    CHECK(f.snapshot(child).level == 38);
    CHECK(f.snapshot(child).tutor == alternative_id);

    constexpr std::uint8_t martial = static_cast<std::uint8_t>(sim::Skill::Martial) + 1;
    const auto change = game::education_command(f.world, child, martial, {});
    REQUIRE(change.has_value());
    CHECK(f.snapshot(child).focus == learning);
    sim::apply(f.world, *change);
    const auto after = f.snapshot(child);
    CHECK(after.focus == martial);
    CHECK(after.level == 0);
    CHECK_FALSE(after.tutor.valid());
}

TEST_CASE("education bridge rejects invalid, foreign and expired choices") {
    EducationFamily f;
    const auto child = f.person(f.house, 1696, 2);
    const auto foreign = f.person(f.other, 1700);
    const auto deceased = f.person(f.house, 1700);
    REQUIRE(f.world.die(deceased, sim::CauseOfDeath::Illness));

    CHECK_FALSE(f.snapshot(foreign).available);
    CHECK_FALSE(f.snapshot(foreign).unavailable.empty());
    CHECK_FALSE(game::education_command(f.world, foreign, 1, {}));
    CHECK_FALSE(f.snapshot(deceased).available);
    CHECK_FALSE(game::education_command(f.world, deceased, 1, {}));
    CHECK_FALSE(game::education_command(f.world, child, 0, {}));
    CHECK_FALSE(game::education_command(f.world, child, sim::kEducationFocusCount + 1, {}));
    CHECK_FALSE(game::education_command(f.world, child, 1, ui::FamilyId(999)));

    REQUIRE(f.snapshot(child).available);
    REQUIRE(game::education_command(f.world, child, 1, {}).has_value());
    (void)f.world.advance_day();
    CHECK_FALSE(f.snapshot(child).available);
    CHECK_FALSE(f.snapshot(child).unavailable.empty());
    CHECK_FALSE(game::education_command(f.world, child, 1, {}));
}
