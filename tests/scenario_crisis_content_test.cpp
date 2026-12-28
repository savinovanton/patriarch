#include "pat/content/campaign.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/opening_crisis.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/core/fixed.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/crisis/stability.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/save.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "../src/content/campaign_rules.hpp"
#include "scenario_source.hpp"

namespace {

using namespace pat;
using namespace pat::scenario_fixture;
namespace crisis = sim::crisis;

constexpr auto kOpening = R"PD(format_version = 1
scenario_crisis "opening" {
    stability_x100 = 5800
    authority_x100 = 6000
    protect_years = 5
    band = 1
    phase = 0
    at_war = yes
    components_x100 = {
        fiscal = 800 war = 1200 recruit = -1200 mood = 0 court = 0 church = 0
        clarity = 0 authority = 0 legacy = 0
    }
    projects = { war = 1 taxes = -1 purges = 0 }
    stances = [
        { house = dynasty:house loyalty_x100 = -2100 suspicion_x100 = 6500 }
        { house = dynasty:crown loyalty_x100 = 1600 }
    ]
}
)PD";

struct Fixture {
    content::ScenarioDefinition definition;
    content::ScenarioPeopleSetup setup;
};

Fixture build_fixture(std::string opening) {
    auto source = scenario_source();
    if (!opening.empty()) {
        auto manifest = std::string(kManifest);
        constexpr std::string_view holdings = "\"holdings.pd\"";
        manifest.insert(manifest.find(holdings) + holdings.size(), " \"crisis.pd\"");
        source.add("scenarios/fixture/scenario.pd", std::move(manifest));
        source.add("scenarios/fixture/crisis.pd", std::move(opening));
    }
    auto loaded = content::load_scenario(source, "fixture");
    if (!loaded) {
        INFO(content::format_errors(loaded.error()));
        REQUIRE(loaded.has_value());
    }
    auto built = content::build_people(loaded.value(), 395);
    if (!built) {
        INFO(content::format_errors(built.error()));
        REQUIRE(built.has_value());
    }
    return {std::move(loaded.value()), std::move(built.value())};
}

}  // namespace

TEST_CASE("scenario crisis: the 1703 court gets its four alignments, opening projects and both routes") {
    const data::DirectorySource source{std::string(PATRIARCH_DATA_DIR)};
    auto definition = content::load_scenario(source, "m1");
    if (!definition) {
        INFO(content::format_errors(definition.error()));
        REQUIRE(definition.has_value());
    }
    auto built = content::build_scenario_world(definition.value(), 7);
    REQUIRE(built.has_value());
    auto& setup = built.value();
    REQUIRE_FALSE(setup.world.crisis().realm.enabled);
    const auto texts = loc::load_localization(source);
    REQUIRE(texts.ok());
    auto session = content::detail::campaign_session(definition.value(), setup, texts.localizer);
    REQUIRE_MESSAGE(session.has_value(), (session.has_value() ? "" : session.error().message));
    REQUIRE(session.value().campaign->crisis != nullptr);
    const auto& opening = setup.world.crisis().realm;
    REQUIRE(opening.enabled == 1);
    CHECK(opening.stability_x100 == 5800);
    CHECK(opening.authority_x100 == 6000);
    CHECK(opening.band == 1);
    CHECK(opening.phase == 1);
    CHECK(opening.emperor == setup.people.at("romanov.petr"));
    CHECK(opening.flags == crisis::kRealmAtWar);
    CHECK(opening.agenda[0].level == 2);
    CHECK(opening.agenda[1].level == 1);
    CHECK(opening.agenda[2].level == 0);
    CHECK(opening.protect_until == sim::Date::from_ymd(1708, 1, 1));
    CHECK(opening.contrib_x100[static_cast<std::size_t>(crisis::Component::Court)] == 390);
    CHECK(opening.contrib_x100[static_cast<std::size_t>(crisis::Component::Clarity)] == 210);
    CHECK(opening.contrib_x100[static_cast<std::size_t>(crisis::Component::Mood)] == 100);
    CHECK(opening.contrib_x100[static_cast<std::size_t>(crisis::Component::Authority)] == 100);
    CHECK(setup.world.crisis().stances.size() == 4);
    const auto verify = [&](const std::string& id, int loyalty, crisis::Stance stance) {
        const auto house = setup.dynasties.at(id);
        const auto* row = setup.world.find_crisis_stance(house);
        REQUIRE(row != nullptr);
        CHECK(row->loyalty_x100 == loyalty);
        CHECK(row->stance == stance);
        CHECK(setup.world.crisis_suspicion_x100(house) == 0);
    };
    verify("golitsyn", -1500, crisis::Stance::Opportunist);
    verify("sheremetev", 1000, crisis::Stance::Opportunist);
    verify("menshikov", 3500, crisis::Stance::Loyalist);
    verify("naryshkin", 2500, crisis::Stance::Loyalist);
    const auto active = [](const sim::World& world, std::string_view flag) {
        return world.has_event_flag({sim::events::ScopeKind::Realm, 0}, sim::events::event_key(flag));
    };
    CHECK(active(setup.world, "fuse_boyar_plot"));
    CHECK_FALSE(active(setup.world, "boyar_plot_loyalist"));
    CHECK_FALSE(active(setup.world, "boyar_plot_usurper"));
    setup.world.set_economy_rules_hash(session.value().content_hash);
    auto live = content::assemble_session(session.value(), std::move(setup.world));
    (void)live.tick();
    const auto count_fuses = [](const sim::World& current) {
        const auto key = sim::events::event_key("plot.fuse_start");
        return std::ranges::count(current.event_state().history, key, &sim::events::HistoryEntry::event_key);
    };
    REQUIRE(count_fuses(live.world()) == 1);
    REQUIRE(std::ranges::count_if(live.pending_internal(), [](const sim::Command& order) {
                return std::holds_alternative<sim::cmd::SetEmperorAgenda>(order.payload);
            }) == 1);
    auto saved = sim::deserialize_save(sim::serialize_save(live.world(), live.pending_internal()));
    REQUIRE(saved.has_value());
    auto restored = content::assemble_session(
        session.value(), std::move(saved.value().world), std::move(saved.value().pending_internal));
    (void)live.tick();
    (void)restored.tick();
    CHECK(active(live.world(), "boyar_plot_loyalist"));
    CHECK(active(live.world(), "boyar_plot_usurper"));
    CHECK(count_fuses(restored.world()) == 1);
    CHECK(restored.world().crisis().realm.agenda_date == sim::Date::from_ymd(1703, 1, 1));
    CHECK(restored.world().crisis().realm.war_fatigue_x100 == 140);
    CHECK(live.world().compute_hash() == restored.world().compute_hash());
    CHECK(std::ranges::equal(live.pending_internal(), restored.pending_internal()));
}

TEST_CASE("scenario crisis: content changes the opening without changing rules") {
    auto text = std::string(kOpening);
    text.replace(text.find("taxes = -1"), std::string_view("taxes = -1").size(), "taxes = 2");
    const auto changed = build_fixture(std::move(text));
    const auto opening =
        content::read_opening_crisis(changed.definition, changed.setup, crisis::CrisisRules::defaults());
    REQUIRE(opening.has_value());
    REQUIRE(opening.value().has_value());
    CHECK(opening.value()->realm.agenda[1].level == 2);
}

TEST_CASE("scenario crisis: absent opening leaves crisis disabled") {
    const auto fixture = build_fixture({});
    const auto opening =
        content::read_opening_crisis(fixture.definition, fixture.setup, crisis::CrisisRules::defaults());
    REQUIRE(opening.has_value());
    CHECK_FALSE(opening.value().has_value());
    CHECK(fixture.setup.world.crisis().realm.enabled == 0);
}

TEST_CASE("scenario crisis: resolves opening realm and stances without changing the world") {
    auto fixture = build_fixture(kOpening);
    const auto crown = fixture.setup.dynasties.at("crown");
    const auto house = fixture.setup.dynasties.at("house");
    auto& world = fixture.setup.world;
    world.set_character_ambition(world.dynasties().head[house.index()], core::Fixed32::from_int(50));
    const auto before = world.compute_hash();

    auto rules = crisis::CrisisRules::defaults();
    rules.balance.stance_plotter_enter = -20;
    rules.balance.stance_loyalist_enter = 15;
    const auto opening = content::read_opening_crisis(fixture.definition, fixture.setup, rules);
    if (!opening) {
        INFO(opening.error().message);
        REQUIRE(opening.has_value());
    }
    REQUIRE(opening.value().has_value());
    const auto& [realm, stances, suspicions] = *opening.value();
    const auto start = fixture.definition.start_date;
    CHECK(realm.enabled == 1);
    CHECK(realm.emperor == fixture.setup.people.at("crown.peter"));
    CHECK(realm.throne_house == crown);
    CHECK(realm.line_house == crown);
    CHECK(realm.reign_start == start);
    CHECK(realm.phase_since == start);
    CHECK(realm.protect_until == sim::Date::from_ymd(1708, 1, 1));
    CHECK(realm.stability_x100 == 5800);
    CHECK(realm.authority_x100 == 6000);
    CHECK(realm.band == 1);
    CHECK(realm.phase == 0);
    CHECK(realm.max_phase == 0);
    CHECK(realm.flags == crisis::kRealmAtWar);
    CHECK(realm.war_fatigue_x100 == 0);
    CHECK(realm.church_conflict_x100 == 0);
    CHECK(realm.external_pressure_x100 == 0);
    CHECK(realm.purge_heat_x100 == 0);
    CHECK(realm.last_calc == sim::kNoDate);
    CHECK(realm.target_x100 == realm.contrib_x100);
    CHECK(realm.contrib_x100[static_cast<std::size_t>(crisis::Component::Fiscal)] == 800);
    CHECK(realm.contrib_x100[static_cast<std::size_t>(crisis::Component::War)] == 1200);
    CHECK(realm.contrib_x100[static_cast<std::size_t>(crisis::Component::Recruit)] == -1200);
    CHECK(realm.agenda[0] ==
          crisis::AgendaItem{rules.find_project(crisis::ProjectKind::War)->slot, 1, start, 0});
    CHECK(realm.agenda[1] ==
          crisis::AgendaItem{rules.find_project(crisis::ProjectKind::Taxes)->slot, -1, start, 0});
    CHECK(realm.agenda[2] ==
          crisis::AgendaItem{rules.find_project(crisis::ProjectKind::Purges)->slot, 0, start, 0});
    REQUIRE(stances.size() == 2);
    CHECK(stances[0] == crisis::StanceRow{house, crisis::Stance::Plotter, -2100, start, sim::kNoDate});
    CHECK(stances[1] == crisis::StanceRow{crown, crisis::Stance::Loyalist, 1600, start, sim::kNoDate});
    REQUIRE(suspicions.size() == 1);
    CHECK(suspicions[0] == crisis::Suspicion{house, 6500, 2, start});
    CHECK(world.compute_hash() == before);

    sim::CommandContent context{};
    context.crisis = &rules;
    const sim::Command command{{}, crisis::opening_realm_command(realm)};
    CHECK_FALSE(sim::validate(world, command, context).has_value());
    REQUIRE(sim::validate(world, command, context, sim::CommandSource::Internal).has_value());
    auto wrong = command;
    ++std::get<sim::cmd::SetRealmState>(wrong.payload).stability_x100;
    CHECK_FALSE(sim::validate(world, wrong, context, sim::CommandSource::Internal).has_value());
    wrong = command;
    std::get<sim::cmd::SetRealmState>(wrong.payload).levels.front() = -1;
    CHECK_FALSE(sim::validate(world, wrong, context, sim::CommandSource::Internal).has_value());

    core::ByteWriter writer;
    sim::write_command(writer, command);
    core::ByteReader reader(writer.data());
    sim::Command decoded;
    REQUIRE(sim::read_command(reader, decoded));
    CHECK(reader.at_end());
    CHECK(decoded == command);
    sim::apply(world, decoded, context);
    CHECK(world.crisis().realm == realm);
    CHECK_FALSE(sim::validate(world, command, context, sim::CommandSource::Internal).has_value());
}

TEST_CASE("scenario crisis: rejects opening values that conflict with the rules or roster") {
    std::string text = kOpening;
    std::string_view from;
    std::string_view to;
    std::string_view expected;
    SUBCASE("stability components must reconcile") {
        from = "fiscal = 800";
        to = "fiscal = 799";
        expected = "opening stability must equal";
    }
    SUBCASE("projects must obey loaded crisis rules") {
        from = "projects = { war = 1";
        to = "projects = { war = -1";
        expected = "outside the crisis rules";
    }
    SUBCASE("stance houses must belong to this scenario") {
        from = "house = dynasty:house";
        to = "house = dynasty:outsider";
        expected = "living scenario house";
    }
    SUBCASE("stance houses must be unique") {
        from = "house = dynasty:crown";
        to = "house = dynasty:house";
        expected = "duplicate opening stance";
    }
    REQUIRE(text.find(from) != std::string::npos);
    text.replace(text.find(from), from.size(), to);
    const auto fixture = build_fixture(std::move(text));
    const auto opening =
        content::read_opening_crisis(fixture.definition, fixture.setup, crisis::CrisisRules::defaults());
    REQUIRE_FALSE(opening.has_value());
    CHECK(opening.error().message.starts_with("scenarios/fixture/crisis.pd:"));
    CHECK(opening.error().message.find(expected) != std::string::npos);
}
