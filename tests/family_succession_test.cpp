#include "pat/content/m1_hot_reload.hpp"
#include "pat/content/m1_scenario.hpp"
#include "pat/mapdata/map_gen.hpp"
#include "pat/sim/events/event_systems.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/succession_disputes.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <string_view>
#include <utility>

#include "family_event_checks.hpp"
#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
namespace ev = pat::sim::events;
constexpr auto kStart = Date::from_ymd(1703, 1, 1);
constexpr DynastyId kHouse{0};
constexpr auto kPurse = economy::AccountRef::of(kHouse);

std::shared_ptr<const ev::EventSet> succession_events() {
    const pat::data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    const auto map = pat::mapdata::generate_map(pat::content::m1_map_params());
    const auto definitions = pat::content::load_m1_definitions(source, map);
    if (!definitions) {
        INFO(definitions.error().message);
        REQUIRE(definitions.has_value());
    }
    const auto compiled = pat::content::build_dev_event_set(definitions.value());
    if (!compiled) {
        INFO(compiled.error().message);
        REQUIRE(compiled.has_value());
    }
    return compiled.value();
}

struct Family {
    World world{kStart, 7};
    CharacterId old_head;
    CharacterId heir;
    CharacterId mother;

    CharacterId person(int age, Sex sex = Sex::Male, CharacterId father = {}, CharacterId mother_id = {}) {
        CharacterInit init;
        init.dynasty = kHouse;
        init.birth_date = Date::from_ymd(kStart.year() - age, 1, 1);
        init.sex = sex;
        init.father = father;
        init.mother = mother_id;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    explicit Family(int age) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kHouse);
        old_head = person(55);
        mother = person(45, Sex::Female);
        REQUIRE(world.marry(old_head, mother));
        heir = person(age, Sex::Male, old_head, mother);
        REQUIRE(world.set_dynasty_head(kHouse, old_head));
        REQUIRE(world.enable_economy());
        REQUIRE(world.set_initial_treasury(kPurse, 2'000));
        pat::test::start_game(world, kHouse);
    }
};

Simulation start(Family& family, const std::shared_ptr<const ev::EventSet>& set) {
    Simulation sim(std::move(family.world));
    auto rules = std::make_shared<SuccessionRules>(SuccessionRules::defaults());
    rules->unpopular_dispute_enabled = false;
    install_succession_systems(sim, rules);
    (void)install_event_systems(sim, set, ev::Catalog::standard());
    return sim;
}

bool offered(const Simulation& sim, std::string_view id) {
    return std::ranges::any_of(sim.world().event_state().queue,
                               [&](const auto& event) { return event.event_key == ev::event_key(id); });
}

void choose(Simulation& sim,
            std::string_view id,
            std::uint8_t option,
            std::string_view chronicle_key,
            CharacterId subject) {
    const auto& queue = sim.world().event_state().queue;
    const auto found =
        std::ranges::find_if(queue, [&](const auto& event) { return event.event_key == ev::event_key(id); });
    REQUIRE(found != queue.end());
    const auto from = sim.world().today() + 1;
    REQUIRE(sim.submit(Command{kHouse, cmd::ChooseEventOption{found->instance, option}}));
    sim.run_days(2);
    CHECK_FALSE(offered(sim, id));

    pat::test::require_decision_note(sim.world(), kHouse, from, chronicle_key, subject);
}

}  // namespace

TEST_CASE("Family succession: real death and accession schedule remembrance in the dynasty") {
    const auto set = succession_events();
    Family family(25);
    auto sim = start(family, set);
    REQUIRE(sim.submit(Command{{}, cmd::Die{family.old_head, CauseOfDeath::Illness}}));
    (void)sim.tick();
    CHECK(sim.world().dynasties().head[kHouse.index()] == family.heir);
    REQUIRE(offered(sim, "life.accession_ceremony"));
    CHECK_FALSE(offered(sim, "life.remember_former_head"));
    CHECK(sim.world().event_state().timers.empty());

    choose(sim, "life.accession_ceremony", 1, "chronicle.life_accession_ceremony_family", family.heir);
    const auto& timers = sim.world().event_state().timers;
    REQUIRE(timers.size() == 1);
    CHECK(timers.front().scope == ev::Scope::make(ev::ScopeKind::Dynasty, kHouse.value()));
    CHECK(timers.front().event_key == ev::event_key("life.remember_former_head"));
    const auto due = timers.front().due;
    CHECK(due >= sim.world().today() + 28);
    while (sim.world().today() + 1 < due) {
        (void)sim.tick();
        CHECK_FALSE(offered(sim, "life.remember_former_head"));
    }
    (void)sim.tick();
    REQUIRE(offered(sim, "life.remember_former_head"));
    CHECK(sim.world().query_chronicle(kHouse, due, sim.world().today(), ChronicleKind::Note).empty());
    choose(sim, "life.remember_former_head", 1, "chronicle.life_former_head_remembered", family.old_head);
    CHECK(sim.world().treasury(kPurse) == 2'000);
}

TEST_CASE("Family succession: appointment of a real regent offers a paid lesson to the minor head") {
    const auto set = succession_events();
    Family family(10);
    auto sim = start(family, set);
    REQUIRE(sim.submit(Command{{}, cmd::Die{family.old_head, CauseOfDeath::Illness}}));
    (void)sim.tick();
    const auto* regency = sim.world().family_regency(kHouse);
    REQUIRE(regency != nullptr);
    CHECK(regency->regent == family.mother);
    CHECK(regency->ward == family.heir);
    REQUIRE(offered(sim, "life.regency_schooling"));
    choose(sim, "life.regency_schooling", 0, "chronicle.life_regency_schooling_lessons", family.heir);
    CHECK(sim.world().treasury(kPurse) == 1'500);
    CHECK(sim.world().characters().skills[family.heir.index()][static_cast<std::size_t>(Skill::Learning)] ==
          pat::core::Fixed32::from_int(1));
}
