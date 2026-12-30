#include "campaign_army.hpp"

#include "pat/content/army_content.hpp"
#include "pat/content/graph_content.hpp"
#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/sim/army/front_math.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::content::detail {

core::Result<CampaignArmy> prepare_campaign_army(sim::World& world,
                                                 const ScenarioDefinition& definition,
                                                 sim::army::FrontState initial_state,
                                                 const ProvinceGraphContent& graph_content) {
    using Result = core::Result<CampaignArmy>;
    namespace army = sim::army;
    const auto fail = [](std::string message) { return Result::err({1, std::move(message)}); };
    const auto* content = scenario_army(definition);
    if (!content || !definition.registry || definition.legacy_demo)
        return fail("campaign army requires a loaded military scenario");
    if (!world.dynasty_mode() || !world.economy_present() || world.today() != definition.start_date ||
        world.army() != army::State{})
        return fail("campaign army requires a fresh pre-tick campaign world");
    if (initial_state < army::FrontState::Peace || initial_state > army::FrontState::Truce)
        return fail("campaign army has an invalid initial front state");
    if (const auto checked = army::validate(content->rules); !checked)
        return fail(checked.error().field + ": " + checked.error().message);

    const auto& registry = *definition.registry;
    const auto& setup = content->military;
    std::map<core::StringId, sim::ProvinceId> provinces;
    for (std::size_t p = 0; p < world.provinces().size(); ++p) {
        const auto id = sim::ProvinceId(static_cast<std::uint32_t>(p));
        if (!world.provinces().name[p].valid() || !provinces.emplace(world.provinces().name[p], id).second)
            return fail("campaign army requires unique province definitions");
    }
    const auto province = [&](std::string_view key) {
        const auto* object = registry.find("province", key);
        if (object) {
            const auto found = provinces.find(object->id);
            if (found != provinces.end())
                return found->second;
        }
        return sim::ProvinceId{};
    };
    const auto capital = province(setup.capital);
    if (!capital.valid())
        return fail("campaign army capital does not belong to the world");
    std::vector<army::Terrain> terrain(world.provinces().size(), army::Terrain{});
    std::vector<army::Fortress> fortresses;
    for (const auto& row : setup.provinces) {
        const auto id = province(row.province);
        if (!id.valid() || terrain[id.index()] != army::Terrain{})
            return fail("campaign military provinces do not match the world");
        terrain[id.index()] = row.terrain;
        if (!row.has_fortress)
            continue;
        army::Fortress fort;
        fort.province = id;
        fort.level = static_cast<std::uint8_t>(row.fortress.level);
        fort.holder = row.fortress.rebels ? army::FortHolder::Rebels : army::FortHolder::Owner;
        fort.garrison = fort.garrison_max = static_cast<std::uint32_t>(row.fortress.garrison);
        fort.stores_days = static_cast<std::uint16_t>(row.fortress.stores_days);
        fort.wall_pm = static_cast<std::uint16_t>(row.fortress.wall_pm);
        fortresses.push_back(fort);
    }
    if (fortresses.size() > army::kMaxFortresses)
        return fail("campaign army has too many fortresses");

    // Reuse a graph already in the scenario registry when available. The calibration's manifest
    // currently omits graph.pd, so its caller supplies the separately loaded graph once.
    std::optional<ProvinceGraphContent> scenario_graph;
    if (registry.find("province_graph", kM1GraphId)) {
        auto built = build_province_graph(registry, kM1GraphId);
        if (!built)
            return fail(format_errors(built.error()));
        scenario_graph = std::move(built).value();
    }
    const auto& keyed_graph = scenario_graph ? *scenario_graph : graph_content;
    auto nodes =
        std::vector<army::GraphNode>(keyed_graph.graph.nodes().begin(), keyed_graph.graph.nodes().end());
    if (keyed_graph.keys.size() != nodes.size())
        return fail("campaign army graph keys do not match its nodes");
    for (std::size_t n = 0; n < nodes.size(); ++n) {
        const auto id = province(keyed_graph.keys[n]);
        if (!id.valid())
            return fail("campaign army graph province does not belong to the world");
        nodes[n].definition = world.provinces().name[id.index()];
    }
    auto graph = army::ProvinceGraph::build(
        std::move(nodes),
        std::vector<army::GraphEdge>(keyed_graph.graph.edges().begin(), keyed_graph.graph.edges().end()));
    if (!graph)
        return fail(std::string(army::graph_issue_name(graph.error().issue)));
    if (!graph.value().connected())
        return fail("campaign army graph is disconnected");
    auto routes = army::Routes::build(world,
                                      std::make_shared<const army::ProvinceGraph>(std::move(graph).value()),
                                      terrain,
                                      content->rules);
    if (!routes)
        return Result::err(routes.error());

    std::vector<army::Army> armies;
    for (const auto& row : setup.armies) {
        army::Army unit;
        unit.owner_kind = static_cast<army::OwnerKind>(row.owner);
        if (row.owner == MilitaryOwner::Dynasty) {
            const auto* owner = registry.find("dynasty", row.dynasty);
            if (!owner)
                return fail("campaign army has an unknown house");
            const auto found = std::ranges::find(world.dynasties().name, owner->id);
            if (found == world.dynasties().name.end())
                return fail("campaign army house does not belong to the world");
            unit.owner = sim::DynastyId(static_cast<std::uint32_t>(found - world.dynasties().name.begin()));
        }
        unit.tag = static_cast<army::ArmyTag>(row.tag);
        unit.pos_kind = army::PosKind::InProvince;
        unit.home = unit.province = province(row.province);
        if (!unit.province.valid())
            return fail("campaign army position does not belong to the world");
        for (std::size_t k = 0; k < unit.comp.size(); ++k)
            unit.comp[k] = static_cast<std::uint32_t>(row.comp[k]);
        unit.quality = static_cast<std::uint8_t>(row.quality);
        unit.experience = static_cast<std::uint8_t>(row.experience);
        unit.morale_x100 = row.morale_x100;
        unit.supply_x100 = row.supply_x100;
        unit.raised_on = world.today();
        if (unit.tag == army::ArmyTag::Levy)
            unit.levy_until = world.today() + content->rules.levy_days;
        // E16-T13 army.commanders applies the real court/age/skill eligibility rules, including
        // vacancies that the ordinary appointment system fills after this opening boundary.
        armies.push_back(unit);
    }
    army::Front north;
    north.front = army::kNorthFront;
    north.state = initial_state;
    north.state_since = world.today();
    north.call_since = initial_state == army::FrontState::War ? world.today() : sim::kNoDate;
    north.pressure_x100 = setup.front.pressure_x100;
    north.enemy_x100 = setup.front.enemy_x100;
    north.fatigue_x100 = setup.front.fatigue_x100;
    north.band = army::front_band(content->rules, north, north.pressure_x100);

    // Typed content has already passed its authoritative builders. Use the actual storage APIs
    // for the remaining structural validation; an error rejects the caller's isolated candidate.
    if (!world.enable_army(capital) ||
        world.add_manpower({army::OwnerKind::Crown, {}}, static_cast<std::uint32_t>(setup.crown_manpower)) !=
            static_cast<std::uint32_t>(setup.crown_manpower))
        return fail("cannot initialize campaign army manpower");
    for (const auto& fort : fortresses)
        if (!world.set_fortress(fort))
            return fail("cannot initialize campaign fortress");
    for (const auto& unit : armies)
        if (!world.create_army(unit))
            return fail("cannot initialize campaign army unit");
    if (!world.set_front(north))
        return fail("cannot initialize campaign northern front");
    const auto problems = army::check_army_invariants(world, content->rules, &routes.value());
    if (!problems.empty())
        return fail(problems.front());
    return Result::ok({std::shared_ptr<const army::ArmyRules>(definition.opening, &content->rules),
                       std::make_shared<const army::Routes>(std::move(routes).value()),
                       content->rules_hash});
}

}  // namespace pat::content::detail
