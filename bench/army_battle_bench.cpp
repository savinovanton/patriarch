#include "pat/sim/army/battle_system.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "../tools/common/army_encounter.hpp"

namespace pat::bench {
namespace {

using namespace sim;
using namespace sim::army;

std::optional<Simulation> field_action() {
    tools::FieldEncounter sample;
    const auto start = Date::from_ymd(1703, 7, 1);
    World world(start, 655);
    if (!world.enable_dynasty_mode())
        return std::nullopt;
    CharacterInit leader;
    leader.dynasty = world.create_dynasty(core::StringId(1));
    leader.birth_date = Date::from_ymd(1663, 1, 1);
    leader.skills[static_cast<std::size_t>(Skill::Martial)] =
        core::Fixed32::from_int(sample.context.martial[1]);
    if (world.create_character(leader) != sample.crown.commander)
        return std::nullopt;
    std::vector<GraphNode> nodes;
    for (std::uint32_t p = 0; p < 3; ++p) {
        const core::StringId name(100 + p);
        if (world.create_province(name, {}, core::Fixed32::from_int(100)) != ProvinceId(p))
            return std::nullopt;
        nodes.push_back({name, 0, 0});
    }
    const auto site = ProvinceId(1);
    if (!world.enable_economy() || !world.enable_army(site))
        return std::nullopt;
    for (std::uint32_t p = 0; p < 3; ++p)
        if (!world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown))
            return std::nullopt;
    auto graph = ProvinceGraph::build(std::move(nodes), {{0, 1, 120, Road::None}, {1, 2, 120, Road::None}});
    if (!graph)
        return std::nullopt;
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    const std::array terrain{Terrain::Plain, sample.context.terrain, Terrain::Plain};
    auto routes = Routes::build(
        world, std::make_shared<const ProvinceGraph>(std::move(graph).value()), terrain, *config.army_rules);
    if (!routes)
        return std::nullopt;
    config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
    for (auto unit : {sample.rebels, sample.crown}) {
        unit.pos_kind = PosKind::InProvince;
        unit.province = unit.home = site;
        unit.raised_on = start;
        if (world.create_army(unit) != unit.id)
            return std::nullopt;
    }
    Simulation simulation(std::move(world), config);
    install_army_battle_system(simulation);
    return simulation;
}

void army_battle_estimate(benchmark::State& state) {
    const auto rules = ArmyRules::defaults();
    const tools::FieldEncounter sample;
    for (auto _ : state) {
        auto result = estimate_battle(rules, sample.rebels, sample.crown, sample.context);
        benchmark::DoNotOptimize(result);
        if (result.p_win_pm != 30 || result.sides[0].power != 850 || result.sides[1].power != 2742) {
            state.SkipWithError("MIL-A2 did not produce the accepted powers and probability");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations());
}

void army_battle_resolve(benchmark::State& state) {
    auto action = field_action();
    if (!action) {
        state.SkipWithError("could not initialize MIL-A2");
        return;
    }
    const auto base = action->world();
    for (auto _ : state) {
        state.PauseTiming();
        action->restore_state(base, {});
        state.ResumeTiming();
        action->tick();
        const auto& turn = action->tick();
        state.PauseTiming();
        const auto& log = action->world().army().battle_log;
        const bool ok = turn.internal_commands.rejected == 0 && log.size() == 1 &&
                        log.front().p_win_pm == 30 && log.front().retreat_to.valid() &&
                        action->world().army_index().contested.empty() &&
                        action->world().army_index().moving.size() == 1;
        state.ResumeTiming();
        if (!ok) {
            state.SkipWithError("expected one recorded fight and one retreat without rejection");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations());
    state.SetLabel("MIL-A2 including both command boundaries and retreat");
}

BENCHMARK(army_battle_estimate)
    ->Name("sim.army_battle_estimate")
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);
BENCHMARK(army_battle_resolve)->Name("sim.army_battle_resolve")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
