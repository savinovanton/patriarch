#include "pat/core/string_interner.hpp"
#include "pat/sim/crisis/agenda_math.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <cstdint>

using namespace pat::sim;
using namespace pat::sim::crisis;

namespace {

constexpr std::size_t kWar = 0;
constexpr std::size_t kTaxes = 1;
constexpr std::size_t kPurges = 2;

struct AgendaFixture {
    World world{Date::from_ymd(1703, 5, 1), 1703};
    std::array<CharacterId, 5> heads;
    CrisisRules rules = CrisisRules::defaults();

    AgendaFixture() {
        REQUIRE(world.enable_dynasty_mode());
        for (std::uint32_t i = 0; i < heads.size(); ++i) {
            const auto house = world.create_dynasty(pat::core::StringId(100 + i));
            REQUIRE(house == DynastyId(i));
            CharacterInit person;
            person.dynasty = house;
            person.sex = Sex::Male;
            person.birth_date = Date::from_ymd(1670, 1, 1);
            heads[i] = world.create_character(person);
            REQUIRE(heads[i].valid());
        }
        REQUIRE(world.enable_economy());
        Realm realm;
        realm.enabled = 1;
        realm.throne_house = realm.line_house = DynastyId(0);
        realm.reign_start = world.today();
        realm.emperor = heads[0];
        realm.stability_x100 = 5800;
        REQUIRE(world.set_crisis_realm(realm));
    }

    void set_stability(std::int32_t stability_x100, bool war = false) {
        auto realm = world.crisis().realm;
        realm.stability_x100 = stability_x100;
        realm.flags = war ? kRealmAtWar : std::uint8_t{0};
        REQUIRE(world.set_crisis_realm(realm));
    }

    void set_crown_treasury(economy::Kopecks amount) {
        REQUIRE(world.set_initial_treasury(economy::AccountRef::crown(), amount));
    }

    void add_plot(std::uint32_t organizer, bool known) {
        Plot plot;
        plot.organizer = DynastyId(organizer);
        plot.organizer_char = heads[organizer];
        plot.candidate = plot.organizer_char;
        plot.target = heads[0];
        plot.created = world.today();
        plot.known = known ? kPlotKnown : std::uint8_t{0};
        REQUIRE(world.add_crisis_plot(plot).has_value());
    }
};

}  // namespace

TEST_CASE("Emperor project threshold ties choose the lower level for either sign") {
    AgendaFixture f;
    f.rules.balance.projects_war_need = 20;
    f.set_stability(5800, true);
    f.set_crown_treasury(f.rules.balance.projects_taxes_low_kop);
    auto agenda = calculate_agenda(f.world, f.rules, 0);
    CHECK(agenda.projects[kWar].project == ProjectKind::War);
    CHECK(agenda.projects[kWar].score_x100 == 2000);
    CHECK(agenda.projects[kWar].level == 0);
    CHECK(calculate_agenda(f.world, f.rules, 1).projects[kWar].level == 1);

    f.set_stability(4900);
    agenda = calculate_agenda(f.world, f.rules, -3);
    CHECK(agenda.projects[kTaxes].project == ProjectKind::Taxes);
    CHECK(agenda.projects[kTaxes].score_x100 == -1500);
    CHECK(agenda.projects[kTaxes].level == -1);
    CHECK(calculate_agenda(f.world, f.rules, -2).projects[kTaxes].level == 0);
}

TEST_CASE("The emperor counters falling stability and responds to crown treasury pressure") {
    AgendaFixture f;
    f.set_crown_treasury(-economy::kMaxTreasuryKop);
    f.set_stability(5800, true);
    const auto calm = calculate_agenda(f.world, f.rules, 0);
    CHECK(calm.projects[kWar].level == 2);
    CHECK(calm.projects[kTaxes].score_x100 == 6000);
    CHECK(calm.projects[kTaxes].level == 2);

    std::array<economy::Breakdown, kProjectCount> details;
    f.set_stability(2500, true);
    const auto falling = calculate_agenda(f.world, f.rules, 3, &details);
    CHECK(falling.projects[kWar].level == 1);
    CHECK(falling.projects[kTaxes].level == 0);
    CHECK(falling.projects[kPurges].score_x100 == 1550);
    CHECK(falling.projects[kWar].score_x100 == 4300);
    economy::Breakdown cost;
    CHECK(project_upkeep(f.rules, ProjectKind::War, falling.projects[kWar].level, &cost) == 15000);
    CHECK(cost.root().code == 16504);
    CHECK(cost.root().unit == economy::Unit::Kopecks);
    CHECK(cost.total() == 15000);
    CHECK(project_upkeep(f.rules, ProjectKind::Taxes, 2) == 0);
    const auto& war = details[kWar];
    CHECK(war.is_consistent());
    CHECK(war.root().code == 16500);
    CHECK(war.root().unit == economy::Unit::Hundredths);
    CHECK(war.total() == falling.projects[kWar].score_x100);
    REQUIRE(war.find(16501) != economy::kNoNode);
    REQUIRE(war.find(16502) != economy::kNoNode);
    REQUIRE(war.find(16503) != economy::kNoNode);
    CHECK(war.node(war.find(16501)).value == 6000);
    CHECK(war.node(war.find(16502)).value == -2000);
    CHECK(war.node(war.find(16503)).value == 300);

    AgendaFixture surplus;
    surplus.set_stability(5800);
    surplus.set_crown_treasury(economy::kMaxTreasuryKop);
    const auto rich = calculate_agenda(surplus.world, surplus.rules, 0);
    CHECK(rich.projects[kTaxes].score_x100 == -2000);
    CHECK(rich.projects[kTaxes].level == -1);
}

TEST_CASE("Purges count only known plots up to the cap and choose the lowest eligible target ID") {
    AgendaFixture f;
    const auto date = f.world.today();
    REQUIRE(f.world.set_crisis_suspicion({DynastyId(0), 9000, 3, date}));
    CHECK_FALSE(calculate_agenda(f.world, f.rules, 0).purge_target.valid());
    REQUIRE(f.world.set_crisis_suspicion({DynastyId(3), 5000, 1, date}));
    REQUIRE(f.world.set_crisis_suspicion({DynastyId(1), 5000, 1, date}));
    REQUIRE(f.world.set_crisis_suspicion({DynastyId(2), 3000, 1, date}));

    f.add_plot(4, false);
    f.add_plot(1, true);
    const auto one_known = calculate_agenda(f.world, f.rules, 0);
    CHECK(one_known.purge_target == DynastyId(1));
    CHECK(one_known.projects[kPurges].project == ProjectKind::Purges);
    CHECK(one_known.projects[kPurges].score_x100 == 7000);
    CHECK(one_known.projects[kPurges].level == 2);

    f.add_plot(2, true);
    f.add_plot(3, true);
    const auto capped = calculate_agenda(f.world, f.rules, 0);
    CHECK(capped.projects[kPurges].score_x100 == 9500);
    CHECK(capped.projects[kPurges].level == 3);
    CHECK(capped.purge_target == DynastyId(1));

    REQUIRE(f.world.set_crisis_suspicion({DynastyId(2), 5100, 1, date}));
    CHECK(calculate_agenda(f.world, f.rules, 0).purge_target == DynastyId(2));
}

TEST_CASE("Emperor project effects use the configured level offset") {
    const auto rules = CrisisRules::defaults();
    CHECK(project_effect(rules, ProjectKind::Taxes, -1, "per_weight_kop") == 40);
    CHECK(project_effect(rules, ProjectKind::Taxes, 0, "per_weight_kop") == 100);
    CHECK(project_effect(rules, ProjectKind::War, 2, "army_upkeep_kop") == 35000);
    CHECK(project_effect(rules, ProjectKind::Purges, 3, "punish_tier") == 2);
    CHECK(project_effect(rules, ProjectKind::War, -1, "army_upkeep_kop") == 0);
    CHECK(project_effect(rules, ProjectKind::Taxes, 3, "army_upkeep_kop") == 0);
}
