#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <utility>

#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using pat::core::Fixed32;
namespace ev = pat::sim::events;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr DynastyId kPlayer{0};
constexpr auto kPurse = economy::AccountRef::of(kPlayer);

std::shared_ptr<const ev::EventSet> authoring_event_set() {
    const pat::data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    const auto definitions = pat::content::load_m1_definitions(source, map);
    if (!definitions) {
        INFO(definitions.error().message);
        REQUIRE(definitions.has_value());
    }
    const auto set = pat::content::build_dev_event_set(definitions.value());
    if (!set) {
        INFO(set.error().message);
        REQUIRE(set.has_value());
    }
    return set.value();
}

struct Household {
    World world{kStart, 7};
    CharacterId head;
    CharacterId mother;

    Household() {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kPlayer);
        head = make_person(Date::from_ymd(1663, 1, 1), Sex::Male);
        mother = make_person(Date::from_ymd(1677, 1, 1), Sex::Female);
        REQUIRE(world.set_dynasty_head(kPlayer, head));
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(kPurse, 500));
        pat::test::start_game(world, kPlayer);
    }

    CharacterId make_person(Date birth, Sex sex) {
        CharacterInit init;
        init.dynasty = kPlayer;
        init.birth_date = birth;
        init.sex = sex;
        init.health = Fixed32::from_int(60);
        init.stress = Fixed32::from_int(20);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    void designate(CharacterId child) {
        family::SuccessionState succession;
        succession.dynasty = kPlayer;
        succession.designated_heir = child;
        REQUIRE(world.set_family_succession(succession));
    }
};

Simulation make_sim(World world, const std::shared_ptr<const ev::EventSet>& set) {
    Simulation sim(std::move(world));
    (void)install_event_systems(sim, set, ev::Catalog::standard());
    return sim;
}

void answer(Simulation& sim, const char* event, CharacterId person, std::uint8_t option) {
    const auto& queue = sim.world().event_state().queue;
    REQUIRE(queue.size() == 1);
    CHECK(queue.front().scope == ev::Scope::make(ev::ScopeKind::Character, person.value()));
    CHECK(queue.front().event_key == ev::event_key(event));
    REQUIRE(sim.submit(Command{kPlayer, cmd::ChooseEventOption{queue.front().instance, option}}));
    sim.run_days(2);
    CHECK(sim.world().event_state().queue.empty());
}

}  // namespace

TEST_CASE("Family pregnancy loss offers care for the mother after an applied Birth command") {
    const auto set = authoring_event_set();
    for (const std::uint8_t option : {std::uint8_t{0}, std::uint8_t{1}}) {
        Household s;
        Pregnancy p;
        p.mother = s.mother;
        p.father = s.head;
        p.conceived = kStart - 60;
        p.due = kStart + 1;
        p.end = PregnancyEnd::Miscarriage;
        REQUIRE(s.world.begin_pregnancy(p));
        auto sim = make_sim(std::move(s.world), set);
        REQUIRE(sim.submit(Command{DynastyId{}, cmd::Birth{s.mother, BirthOutcome::Miscarriage, {}}}));
        (void)sim.tick();
        CHECK_FALSE(sim.world().is_pregnant(s.mother));
        const auto unity = sim.world().dynasties().unity[kPlayer.index()];
        answer(sim, "life.pregnancy_loss", s.mother, option);
        CHECK(sim.world().treasury(kPurse) == (option == 0 ? 200 : 500));
        CHECK(sim.world().characters().health[s.mother.index()] == Fixed32::from_int(option == 0 ? 64 : 60));
        CHECK(sim.world().characters().stress[s.mother.index()] == Fixed32::from_int(option == 0 ? 14 : 18));
        if (option == 1) {
            CHECK(sim.world().dynasties().unity[kPlayer.index()] == unity + Fixed32::from_int(1));
        }
    }
}

TEST_CASE("Family heir education uses normal pulse and records the chosen focus") {
    const auto set = authoring_event_set();
    for (const std::uint8_t option : {std::uint8_t{0}, std::uint8_t{1}}) {
        Household s;
        (void)s.make_person(Date::from_ymd(1694, 1, 1), Sex::Male);  // Same age, not designated.
        const auto heir = s.make_person(Date::from_ymd(1694, 1, 1), Sex::Female);
        s.designate(heir);
        auto sim = make_sim(std::move(s.world), set);
        for (int day = 0; day < 40 && sim.world().event_state().queue.empty(); ++day) {
            (void)sim.tick();
        }
        answer(sim, "life.heir_education", heir, option);
        const auto skill = option == 0 ? Skill::Diplomacy : Skill::Stewardship;
        CHECK(sim.world().characters().education_focus[heir.index()] == static_cast<int>(skill) + 1);
        sim.run_days(60);
        CHECK(sim.world().event_state().queue.empty());
    }
    Household s;
    s.designate(s.make_person(Date::from_ymd(1687, 1, 1), Sex::Female));
    auto sim = make_sim(std::move(s.world), set);
    sim.run_days(40);
    CHECK(sim.world().event_state().queue.empty());  // No offer at age 16.
}
