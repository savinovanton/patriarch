#include "pat/content/army_content.hpp"
#include "pat/content/graph_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "../src/content/campaign_army.hpp"

namespace {
using namespace pat;

sim::ProvinceId
province(const sim::World& world, const content::ScenarioDefinition& definition, std::string_view key) {
    const auto* object = definition.registry->find("province", key);
    REQUIRE(object);
    const auto found = std::ranges::find(world.provinces().name, object->id);
    REQUIRE(found != world.provinces().name.end());
    return sim::ProvinceId(static_cast<std::uint32_t>(found - world.provinces().name.begin()));
}

content::ProvinceGraphContent graph_content() {
    const data::DirectorySource source(PATRIARCH_DATA_DIR);
    auto graph = content::load_province_graph_content(source, content::kM1GraphId);
    REQUIRE_MESSAGE(graph.has_value(), (graph ? "" : content::format_errors(graph.error())));
    return std::move(graph).value();
}
}  // namespace

TEST_CASE("campaign army explicitly binds the real M1 opening world and military content") {
    auto loaded = content::load_scenario(PATRIARCH_DATA_DIR, "m1");
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? "" : content::format_errors(loaded.error())));
    const auto& definition = loaded.value();
    auto setup = content::build_scenario_world(definition, 1);
    REQUIRE_MESSAGE(setup.has_value(), (setup ? "" : content::format_errors(setup.error())));
    auto& world = setup.value().world;
    const auto* military = content::scenario_army(definition);
    REQUIRE(military);
    REQUIRE_FALSE(world.army_enabled());
    REQUIRE(world.provinces().size() == 324);
    const auto original_provinces = world.provinces().name;
    const auto original_people = world.characters().name.size();
    auto graph = graph_content();
    const auto graph_hash = graph.graph.hash();

    // Definition IDs from an unrelated registry must never leak into command content. Binding uses
    // graph keys, even when its incoming node IDs are unbound.
    auto nodes = std::vector<sim::army::GraphNode>(graph.graph.nodes().begin(), graph.graph.nodes().end());
    for (auto& node : nodes)
        node.definition = {};
    auto unbound = sim::army::ProvinceGraph::build(
        std::move(nodes),
        std::vector<sim::army::GraphEdge>(graph.graph.edges().begin(), graph.graph.edges().end()));
    REQUIRE(unbound);
    graph.graph = std::move(unbound).value();

    auto bound = content::detail::prepare_campaign_army(world, definition, sim::army::FrontState::War, graph);
    REQUIRE_MESSAGE(bound.has_value(), (bound ? "" : bound.error().message));
    REQUIRE(bound.value().rules);
    REQUIRE(bound.value().routes);
    CHECK(bound.value().rules.get() == &military->rules);
    CHECK(bound.value().rules_hash == military->rules_hash);
    CHECK(bound.value().rules_hash == bound.value().rules->hash());
    CHECK(world.provinces().name == original_provinces);
    CHECK(world.characters().name.size() == original_people);
    CHECK(world.army().meta.capital == province(world, definition, "ru_moskva"));
    CHECK(world.army().meta.crown_manpower == 2000);
    const auto& routes = *bound.value().routes;
    CHECK(routes.graph().node_count() == 324);
    CHECK(routes.graph().hash() == graph_hash);
    CHECK(routes.graph().connected());
    CHECK(routes.state_problem(world) == nullptr);
    for (const auto& row : military->military.provinces)
        CHECK(routes.terrain(province(world, definition, row.province)) == row.terrain);
    for (std::size_t n = 0; n < graph.keys.size(); ++n) {
        const auto id = province(world, definition, graph.keys[n]);
        CHECK(routes.graph().nodes()[n].definition == world.provinces().name[id.index()]);
    }
    for (const auto& edge : graph.graph.edges()) {
        const auto from = province(world, definition, graph.keys[edge.a]);
        const auto to = province(world, definition, graph.keys[edge.b]);
        const auto* actual = routes.edge(from, to);
        REQUIRE(actual);
        CHECK(*actual == edge);
    }

    REQUIRE(world.army().fortresses.size() == 3);
    for (const auto key : {"ru_moskva", "ru_kolomna", "ru_serpukhov"}) {
        const auto* fort = world.find_fortress(province(world, definition, key));
        REQUIRE(fort);
        CHECK(fort->level == (std::string_view(key) == "ru_moskva" ? 2 : 1));
        CHECK(fort->holder == sim::army::FortHolder::Owner);
        CHECK(fort->garrison == 400);
        CHECK(fort->garrison_max == 400);
        CHECK(fort->stores_days == 90);
        CHECK(fort->wall_pm == 1000);
    }
    REQUIRE(world.army().armies.size() == military->military.armies.size());
    REQUIRE(world.army().armies.size() == 2);
    for (std::size_t i = 0; i < military->military.armies.size(); ++i) {
        const auto& row = military->military.armies[i];
        const auto& unit = world.army().armies[i];
        CHECK(unit.owner_kind == sim::army::OwnerKind::Crown);
        CHECK_FALSE(unit.owner.valid());
        CHECK(unit.tag == static_cast<sim::army::ArmyTag>(row.tag));
        CHECK(unit.pos_kind == sim::army::PosKind::InProvince);
        CHECK(unit.province == province(world, definition, row.province));
        CHECK(unit.home == unit.province);
        CHECK(unit.raised_on == definition.start_date);
        CHECK(unit.quality == row.quality);
        CHECK(unit.experience == row.experience);
        CHECK(unit.morale_x100 == row.morale_x100);
        CHECK(unit.supply_x100 == row.supply_x100);
        for (std::size_t k = 0; k < unit.comp.size(); ++k)
            CHECK(unit.comp[k] == static_cast<std::uint32_t>(row.comp[k]));
        CHECK_FALSE(unit.commander.valid());  // The installed E16-T13 system owns office appointments.
        if (unit.tag == sim::army::ArmyTag::Guard) {
            CHECK(unit.size() == 1600);
            CHECK(unit.province == province(world, definition, "ru_moskva"));
        } else {
            CHECK(unit.size() == 2200);
            CHECK(unit.province == province(world, definition, "ru_kolomna"));
        }
    }
    REQUIRE(world.army().fronts.size() == 1);
    const auto* north = world.find_front(sim::army::kNorthFront);
    REQUIRE(north);
    CHECK(north->state == sim::army::FrontState::War);
    CHECK(north->state_since == definition.start_date);
    CHECK(north->call_since == definition.start_date);
    CHECK(north->pressure_x100 == 5000);
    CHECK(north->enemy_x100 == 3000);
    CHECK(north->fatigue_x100 == military->military.front.fatigue_x100);
    CHECK(world.check_invariants().empty());
    CHECK(sim::army::check_army_invariants(world, *bound.value().rules, &routes).empty());

    sim::SimulationConfig config;
    config.army_rules = bound.value().rules;
    config.army_routes = bound.value().routes;
    sim::Simulation simulation(std::move(world), std::move(config));
    CHECK(simulation.installed_rules().army == bound.value().rules.get());
    CHECK(simulation.installed_rules().army_routes == bound.value().routes.get());
    CHECK(simulation.installed_rules().army_routes->state_problem(simulation.world()) == nullptr);
}

TEST_CASE(
    "campaign army rejects invalid candidates before enabling and preserves the requested front state") {
    auto loaded = content::load_scenario(PATRIARCH_DATA_DIR, "m1");
    REQUIRE_MESSAGE(loaded.has_value(), (loaded ? "" : content::format_errors(loaded.error())));
    auto definition = std::move(loaded).value();
    auto setup = content::build_scenario_world(definition, 2);
    REQUIRE_MESSAGE(setup.has_value(), (setup ? "" : content::format_errors(setup.error())));
    auto& world = setup.value().world;
    auto graph = graph_content();
    const auto before = world.compute_hash();
    const auto bind = [&](const content::ScenarioDefinition& selected,
                          sim::army::FrontState state,
                          const content::ProvinceGraphContent& selected_graph) {
        return content::detail::prepare_campaign_army(world, selected, state, selected_graph);
    };
    const auto registry = definition.registry;
    definition.registry.reset();
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    definition.registry = registry;
    const auto opening = definition.opening;
    definition.opening.reset();
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    definition.opening = opening;
    CHECK_FALSE(bind(definition, static_cast<sim::army::FrontState>(0), graph));
    const auto start_date = definition.start_date;
    definition.start_date = start_date + 1;
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    definition.start_date = start_date;
    const auto first_key = graph.keys.front();
    graph.keys.front() = "not_a_campaign_province";
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    graph.keys.front() = first_key;
    const auto second_key = graph.keys[1];
    graph.keys[1] = first_key;
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    graph.keys[1] = second_key;
    const auto last_key = graph.keys.back();
    graph.keys.pop_back();
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    graph.keys.push_back(last_key);
    CHECK_FALSE(world.army_enabled());
    CHECK(world.compute_hash() == before);

    auto bound = bind(definition, sim::army::FrontState::Tension, graph);
    REQUIRE_MESSAGE(bound.has_value(), (bound ? "" : bound.error().message));
    REQUIRE(world.find_front(sim::army::kNorthFront));
    CHECK(world.find_front(sim::army::kNorthFront)->state == sim::army::FrontState::Tension);
    CHECK(world.find_front(sim::army::kNorthFront)->call_since == sim::kNoDate);
    const auto enabled = world.compute_hash();
    CHECK_FALSE(bind(definition, sim::army::FrontState::War, graph));
    CHECK(world.compute_hash() == enabled);
}
