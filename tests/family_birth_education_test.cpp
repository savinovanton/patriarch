#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#include "family_event_checks.hpp"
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

Simulation make_sim(World world,
                    const std::shared_ptr<const ev::EventSet>& set,
                    std::shared_ptr<const SuccessionRules> rules = {}) {
    SimulationConfig config;
    config.succession_rules = std::move(rules);
    Simulation sim(std::move(world), std::move(config));
    (void)install_event_systems(sim, set, ev::Catalog::standard());
    return sim;
}

void answer(Simulation& sim,
            const char* event,
            CharacterId person,
            std::uint8_t option,
            std::string_view chronicle_key) {
    const auto& queue = sim.world().event_state().queue;
    REQUIRE(queue.size() == 1);
    CHECK(queue.front().scope == ev::Scope::make(ev::ScopeKind::Character, person.value()));
    CHECK(queue.front().event_key == ev::event_key(event));
    const auto from = sim.world().today() + 1;
    REQUIRE(sim.submit(Command{kPlayer, cmd::ChooseEventOption{queue.front().instance, option}}));
    sim.run_days(2);
    CHECK(sim.world().event_state().queue.empty());

    pat::test::require_decision_note(sim.world(), kPlayer, from, chronicle_key, person);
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
        const auto key = option == 0 ? "chronicle.life_pregnancy_loss_support"
                                     : "chronicle.life_pregnancy_loss_family_ceremony";
        answer(sim, "life.pregnancy_loss", s.mother, option, key);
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
        const auto key =
            option == 0 ? "chronicle.life_heir_education_court" : "chronicle.life_heir_education_estate";
        answer(sim, "life.heir_education", heir, option, key);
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

TEST_CASE("Family birth admits an eligible newborn without appointing an heir") {
    const auto set = authoring_event_set();
    struct Case {
        Legitimacy legitimacy;
        Sex sex;
        FemaleSuccession female_policy;
        bool illegitimate_inherit;
        bool has_rules;
        bool expect_offer;
    };
    const std::array cases{
        Case{Legitimacy::Legitimate, Sex::Male, FemaleSuccession::IfNoAdultMale, false, true, true},
        Case{Legitimacy::Illegitimate, Sex::Male, FemaleSuccession::IfNoAdultMale, false, true, false},
        Case{Legitimacy::Illegitimate, Sex::Male, FemaleSuccession::IfNoAdultMale, true, true, true},
        Case{Legitimacy::Legitimate, Sex::Female, FemaleSuccession::IfNoAdultMale, false, true, false},
        Case{Legitimacy::Legitimate, Sex::Female, FemaleSuccession::Always, false, true, true},
        Case{Legitimacy::Legitimate, Sex::Male, FemaleSuccession::IfNoAdultMale, false, false, false},
    };
    for (const auto& test : cases) {
        Household s;
        const auto adult_son = s.make_person(Date::from_ymd(1682, 1, 1), Sex::Male);
        s.designate(adult_son);  // An eligible child does not replace the existing designated heir.
        Pregnancy p;
        p.mother = s.mother;
        p.father = s.head;
        p.conceived = kStart - 255;
        p.due = kStart + 1;
        p.legitimacy = test.legitimacy;
        REQUIRE(s.world.begin_pregnancy(p));
        auto rules = std::make_shared<SuccessionRules>(SuccessionRules::defaults());
        rules->female_succession = test.female_policy;
        rules->illegitimate_inherit = test.illegitimate_inherit;
        auto sim = make_sim(std::move(s.world), set, test.has_rules ? rules : nullptr);
        CharacterInit init;
        init.dynasty = kPlayer;
        init.sex = test.sex;
        init.legitimacy = Legitimacy::Legitimate;  // Birth uses the pregnancy's recorded legitimacy.
        REQUIRE(sim.submit(Command{DynastyId{}, cmd::Birth{s.mother, BirthOutcome::Live, init}}));
        (void)sim.tick();
        CHECK_FALSE(sim.world().is_pregnant(s.mother));
        const auto children = sim.world().living();
        REQUIRE(children.size() == 4);
        const auto newborn = children.back();
        CHECK(sim.world().characters().legitimacy[newborn.index()] == test.legitimacy);
        CHECK(sim.world().family_succession(kPlayer)->designated_heir == adult_son);
        const auto succession = resolve_successor(sim.world(), *rules, kPlayer, s.head);
        const bool in_order = std::ranges::any_of(
            succession.order, [newborn](const SuccessionCandidate& row) { return row.character == newborn; });
        CHECK((test.has_rules && in_order) == test.expect_offer);
        CHECK(succession_inheritance_eligible(sim.world(), *rules, kPlayer, s.head, newborn) == in_order);
        const auto vacated = resolve_successor(sim.world(), *rules, kPlayer);
        CHECK(succession_inheritance_eligible(sim.world(), *rules, kPlayer, {}, newborn) ==
              std::ranges::any_of(vacated.order, [newborn](const SuccessionCandidate& row) {
                  return row.character == newborn;
              }));
        if (!test.expect_offer) {
            CHECK(sim.world().event_state().queue.empty());
            continue;
        }
        if (test.legitimacy == Legitimacy::Illegitimate) {
            const auto prestige = sim.world().dynasties().prestige[kPlayer.index()];
            answer(sim, "life.heir_birth", newborn, 0, "chronicle.life_heir_birth_court");
            CHECK(sim.world().treasury(kPurse) == 200);
            CHECK(sim.world().dynasties().prestige[kPlayer.index()] == prestige + Fixed32::from_int(2));
        } else {
            const auto unity = sim.world().dynasties().unity[kPlayer.index()];
            answer(sim, "life.heir_birth", newborn, 1, "chronicle.life_heir_birth_family");
            CHECK(sim.world().dynasties().unity[kPlayer.index()] == unity + Fixed32::from_int(1));
        }
        CHECK(sim.world().family_succession(kPlayer)->designated_heir == adult_son);
    }
}
