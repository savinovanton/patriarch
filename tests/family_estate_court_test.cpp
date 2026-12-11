#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <filesystem>
#include <utility>
#include <vector>

#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
using pat::core::Fixed32;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr DynastyId kFirst{0};
constexpr DynastyId kSecond{1};

struct Households {
    World world{kStart, 7};
    CharacterId father;
    CharacterId older;
    CharacterId heir;
    CharacterId bride;

    Households() {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kFirst);
        REQUIRE(world.create_dynasty(pat::core::StringId(2)) == kSecond);
        REQUIRE(world.create_province(pat::core::StringId(3), kFirst, Fixed32::from_int(100)).valid());

        CharacterInit init;
        init.dynasty = kFirst;
        init.birth_date = Date::from_ymd(1659, 1, 1);
        father = world.create_character(init);
        REQUIRE(world.set_dynasty_head(kFirst, father));
        init.father = father;
        init.birth_date = Date::from_ymd(1681, 1, 1);
        older = world.create_character(init);
        init.birth_date = Date::from_ymd(1687, 1, 2);
        heir = world.create_character(init);
        init.dynasty = kSecond;
        init.father = {};
        init.sex = Sex::Female;
        init.birth_date = Date::from_ymd(1680, 1, 1);
        bride = world.create_character(init);
        REQUIRE(world.set_dynasty_head(kSecond, bride));

        family::SuccessionState succession;
        succession.dynasty = kFirst;
        succession.designated_heir = heir;
        REQUIRE(world.set_family_succession(succession));
        REQUIRE(world.enable_economy());
    }
};

std::vector<ev::Instance> offers(World const& world, char const* id) {
    std::vector<ev::Instance> result;
    for (const auto& instance : world.event_state().queue) {
        if (instance.event_key == ev::event_key(id)) {
            result.push_back(instance);
        }
    }
    return result;
}

}  // namespace

TEST_CASE("Family estate and court: senior son, designated heir and one wedding host") {
    const pat::data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    const auto definitions = pat::content::load_m1_definitions(source, map);
    if (!definitions) {
        INFO(definitions.error().message);
        REQUIRE(definitions.has_value());
    }
    const auto events = pat::content::build_dev_event_set(definitions.value());
    if (!events) {
        INFO(events.error().message);
        REQUIRE(events.has_value());
    }

    SUBCASE("A younger son does not request land and coming of age reaches the designated heir") {
        Households s;
        pat::test::start_game(s.world, kFirst);
        Simulation sim(std::move(s.world));
        (void)install_event_systems(sim, events.value(), ev::Catalog::standard());
        REQUIRE(sim.submit(Command{{}, cmd::ComeOfAge{s.heir, 0, {}}}));
        (void)sim.tick();
        const auto maturity = offers(sim.world(), "life.heir_comes_of_age");
        REQUIRE(maturity.size() == 1);
        CHECK(maturity.front().scope == ev::Scope::make(ev::ScopeKind::Character, s.heir.value()));
        REQUIRE(sim.submit(Command{kFirst, cmd::ChooseEventOption{maturity.front().instance, 0}}));
        sim.run_days(3);
        CHECK(sim.world().characters().skills[s.heir.index()][static_cast<std::size_t>(Skill::Diplomacy)] ==
              Fixed32::from_int(2));

        const auto estate = offers(sim.world(), "life.elder_son_estate");
        REQUIRE(estate.size() == 1);
        CHECK(estate.front().scope == ev::Scope::make(ev::ScopeKind::Character, s.older.value()));
        REQUIRE(sim.submit(Command{kFirst, cmd::ChooseEventOption{estate.front().instance, 0}}));
        sim.run_days(2);
        CHECK(sim.world().has_event_flag(ev::Scope::make(ev::ScopeKind::Character, s.older.value()),
                                         ev::event_key("life_estate_review_promised")));
        CHECK(sim.world().provinces().owner[0] == kFirst);
    }

    SUBCASE("When the bride is the player only her family receives an offer") {
        Households s;
        pat::test::start_game(s.world, kSecond);
        Simulation sim(std::move(s.world));
        (void)install_event_systems(sim, events.value(), ev::Catalog::standard());
        REQUIRE(sim.submit(Command{{}, cmd::Marry{s.bride, s.older}}));
        (void)sim.tick();
        const auto wedding = offers(sim.world(), "life.wedding_reception");
        REQUIRE(wedding.size() == 1);
        CHECK(wedding.front().recipient == kSecond);
        CHECK(wedding.front().scope == ev::Scope::make(ev::ScopeKind::Character, s.bride.value()));
        CHECK(wedding.front().avail_mask == 0b10);
        REQUIRE(sim.submit(Command{kSecond, cmd::ChooseEventOption{wedding.front().instance, 1}}));
        sim.run_days(2);
        CHECK(offers(sim.world(), "life.wedding_reception").empty());
        int fired = 0;
        for (const auto& history : sim.world().event_state().history) {
            if (history.event_key == ev::event_key("life.wedding_reception") &&
                history.outcome == ev::HistoryOutcome::Fired) {
                ++fired;
            }
        }
        CHECK(fired == 1);
    }
}
