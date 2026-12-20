#include "pat/game/family_tree.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>

#include "ui_loc_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat;

namespace {

struct TreeFamily {
    sim::World world{sim::Date::from_ymd(1703, 1, 1), 7};
    sim::DynastyId house;
    sim::DynastyId other;
    sim::CharacterId grandfather;
    sim::CharacterId head;
    sim::CharacterId wife;
    sim::CharacterId son;
    sim::CharacterId daughter;
    sim::CharacterId unrelated;

    TreeFamily() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(core::StringId(0));
        other = world.create_dynasty(core::StringId(1));
        grandfather = add(house, 1625, sim::Sex::Male);
        head = add(house, 1660, sim::Sex::Male, grandfather);
        wife = add(other, 1665, sim::Sex::Female);
        REQUIRE(world.marry(head, wife));
        son = add(house, 1685, sim::Sex::Male, head, wife);
        daughter = add(other, 1688, sim::Sex::Female, head, wife);
        unrelated = add(other, 1660, sim::Sex::Male);
        REQUIRE(world.set_dynasty_head(house, head));
        REQUIRE(world.set_dynasty_head(other, unrelated));
        REQUIRE(world.die(grandfather, sim::CauseOfDeath::OldAge));
        test::start_game(world, house);
    }

    sim::CharacterId add(sim::DynastyId dynasty,
                         int year,
                         sim::Sex sex,
                         sim::CharacterId father = {},
                         sim::CharacterId mother = {}) {
        sim::CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = sim::Date::from_ymd(year, 1, 1);
        init.sex = sex;
        init.father = father;
        init.mother = mother;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
};

const ui::FamilyPerson& person(const ui::FamilyTreeSnapshot& tree, sim::CharacterId id) {
    const auto found = std::find_if(tree.people.begin(), tree.people.end(), [&](const auto& entry) {
        return entry.id.value() == id.value();
    });
    REQUIRE(found != tree.people.end());
    return *found;
}

}  // namespace

TEST_CASE("family bridge preserves actual family links, external relatives and archived people") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    const auto before = f.world.compute_hash();
    const auto tree = game::family_tree_snapshot(loc, f.world, f.head);
    CHECK(tree.house == game::dynasty_name(f.house));
    CHECK(tree.head.value() == f.head.value());
    CHECK(tree.focus.value() == f.head.value());
    CHECK(tree.heir.value() ==
          sim::resolve_successor(f.world, sim::SuccessionRules::defaults(), f.house, f.head).winner.value());
    REQUIRE(tree.people.size() == 5);
    CHECK(person(tree, f.head).father.value() == f.grandfather.value());
    CHECK(person(tree, f.head).spouse.value() == f.wife.value());
    CHECK(person(tree, f.wife).spouse.value() == f.head.value());
    CHECK(person(tree, f.son).father.value() == f.head.value());
    CHECK(person(tree, f.son).mother.value() == f.wife.value());
    CHECK(person(tree, f.daughter).father.value() == f.head.value());
    CHECK_FALSE(person(tree, f.wife).member);
    CHECK_FALSE(person(tree, f.daughter).member);
    CHECK(person(tree, f.son).member);
    const auto& dead = person(tree, f.grandfather);
    CHECK(dead.archived);
    CHECK(dead.birth_year == 1625);
    CHECK(dead.death_year == 1703);
    CHECK(dead.age == 78);
    CHECK(dead.full_name == game::character_display_name(f.world, f.grandfather));
    CHECK_FALSE(dead.name.empty());
    CHECK_FALSE(dead.spouse.valid());
    CHECK(game::family_tree_snapshot(loc, f.world, f.head) == tree);
    CHECK(f.world.compute_hash() == before);

    const auto card = game::character_snapshot(loc, f.world, f.head);
    CHECK(dead.name == "Василий");
    CHECK(card.given_name == "Иван");
    CHECK(card.patronymic == "Васильевич");
    CHECK(game::character_snapshot(loc, f.world, f.son).patronymic == "Иванович");
    CHECK(game::character_snapshot(loc, f.world, f.daughter).patronymic == "Ивановна");
    REQUIRE(card.family.size() == 4);
    CHECK(card.family.front().name == dead.full_name);
    CHECK(card.family[1].name == person(tree, f.wife).full_name);
    const auto partner = game::character_snapshot(loc, f.world, f.wife);
    REQUIRE_FALSE(partner.family.empty());
    CHECK(partner.family.front().name == person(tree, f.head).full_name);
    CHECK(partner.family.front().kinship.starts_with(loc.format("ui.character.kin.husband")));
    const auto son_card = game::character_snapshot(loc, f.world, f.son);
    CHECK(son_card.heir == (tree.heir.value() == f.son.value()));
}

TEST_CASE("family bridge shows each living relative's opinion of the selected character") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    REQUIRE(f.world.add_opinion(f.wife, f.head, core::Fixed32::from_ratio(81, 2), 1));
    REQUIRE(f.world.add_opinion(f.head, f.wife, core::Fixed32::from_int(-8), 1));
    REQUIRE(f.world.add_opinion(f.son, f.head, core::Fixed32::from_int(10), 1));
    f.world.set_character_stress(f.son, core::Fixed32::from_int(90));
    const auto before = f.world.compute_hash();
    const auto card = game::character_snapshot(loc, f.world, f.head);
    REQUIRE(card.family.size() == 4);
    CHECK(card.family[0].opinion_key.empty());  // archived father
    CHECK(card.family[1].opinion == 41);
    CHECK(card.family[1].opinion_key == "ui.character.opinion.favourable");
    CHECK(card.family[2].opinion_key == "ui.character.opinion.good");
    CHECK(card.family[3].opinion == 0);
    CHECK(card.family[3].opinion_key == "ui.character.opinion.neutral");
    CHECK(loc.resolves(card.family[3].opinion_key));
    const auto spouse = game::character_snapshot(loc, f.world, f.wife);
    REQUIRE_FALSE(spouse.family.empty());
    CHECK(spouse.family[0].opinion == -8);
    CHECK(spouse.family[0].opinion_key == "ui.character.opinion.cool");
    const auto son = game::character_snapshot(loc, f.world, f.son);
    CHECK(son.stress_label == "ui.character.level.critical");
    CHECK(loc.resolves(son.stress_label));
    CHECK(f.world.compute_hash() == before);
}

TEST_CASE("family bridge falls back to the saved player and switches to an external relative's house") {
    TreeFamily f;
    const auto& loc = test::ui_localizer();
    const auto tree = game::family_tree_snapshot(loc, f.world);
    CHECK(tree.focus.value() == f.head.value());
    CHECK(game::family_tree_snapshot(loc, f.world, sim::CharacterId(100000)) == tree);
    const auto other = game::family_tree_snapshot(loc, f.world, f.wife);
    CHECK(other.focus.value() == f.wife.value());
    CHECK(other.house == game::dynasty_name(f.other));
    CHECK(person(other, f.wife).member);
    CHECK_FALSE(person(other, f.head).member);
    const auto archived = game::family_tree_snapshot(loc, f.world, f.grandfather);
    CHECK(archived.focus.value() == f.grandfather.value());
    CHECK(person(archived, f.grandfather).archived);
}

TEST_CASE("family bridge preserves childless former marriages alongside the current marriage") {
    TreeFamily f;
    const auto former = f.add(f.house, 1670, sim::Sex::Female);
    const auto current = f.add(f.house, 1672, sim::Sex::Female);
    REQUIRE(f.world.marry(f.unrelated, former));
    REQUIRE(f.world.die(former, sim::CauseOfDeath::Illness));

    const auto& loc = test::ui_localizer();
    const auto widowed = game::family_tree_snapshot(loc, f.world, f.unrelated);
    const auto& widower = person(widowed, f.unrelated);
    CHECK_FALSE(widower.spouse.valid());
    REQUIRE(widower.former_spouses.size() == 1);
    CHECK(widower.former_spouses.front().value() == former.value());
    const auto& deceased = person(widowed, former);
    CHECK(deceased.archived);
    CHECK_FALSE(deceased.spouse.valid());
    REQUIRE(deceased.former_spouses.size() == 1);
    CHECK(deceased.former_spouses.front().value() == f.unrelated.value());

    REQUIRE(f.world.marry(f.unrelated, current));
    const auto remarried = game::family_tree_snapshot(loc, f.world, f.unrelated);
    const auto& husband = person(remarried, f.unrelated);
    CHECK(husband.spouse.value() == current.value());
    REQUIRE(husband.former_spouses.size() == 1);
    CHECK(husband.former_spouses.front().value() == former.value());
    CHECK(person(remarried, current).spouse.value() == f.unrelated.value());
    CHECK(person(remarried, current).former_spouses.empty());
    CHECK(person(remarried, former).former_spouses == deceased.former_spouses);
}

TEST_CASE("family bridge returns empty for an empty world and never invents links for isolated people") {
    sim::World world(sim::Date::from_ymd(1703, 1, 1), 9);
    const auto& loc = test::ui_localizer();
    CHECK(game::family_tree_snapshot(loc, world) == ui::FamilyTreeSnapshot{});
    const auto house = world.create_dynasty(core::StringId(0));
    sim::CharacterInit init;
    init.dynasty = house;
    init.birth_date = sim::Date::from_ymd(1670, 1, 1);
    const auto isolated = world.create_character(init);
    const auto tree = game::family_tree_snapshot(loc, world);
    REQUIRE(tree.people.size() == 1);
    CHECK(tree.focus.value() == isolated.value());
    CHECK_FALSE(tree.heir.valid());
    CHECK_FALSE(tree.people.front().father.valid());
    CHECK_FALSE(tree.people.front().mother.valid());
    CHECK_FALSE(tree.people.front().spouse.valid());
}
