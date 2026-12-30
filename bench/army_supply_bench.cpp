#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pat::bench {
namespace {
using namespace sim;
using namespace sim::army;
constexpr NodeIndex kDistricts = 100;
constexpr auto kStart = Date::from_ymd(1703, 7, 1);

std::optional<Simulation> supply_campaign(std::vector<Army>& expected) {
    World world(kStart, 654);
    if (!world.enable_dynasty_mode())
        return std::nullopt;
    std::array<DynastyId, 20> houses{};
    for (std::size_t n = 0; n < houses.size(); ++n) {
        houses[n] = world.create_dynasty(core::StringId(static_cast<std::uint32_t>(n + 1)));
        if (!houses[n].valid())
            return std::nullopt;
    }
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    for (NodeIndex p = 0; p < kDistricts; ++p) {
        const core::StringId name(100U + p);
        if (world.create_province(name, houses[p % houses.size()], core::Fixed32::from_int(100)) !=
            ProvinceId(p))
            return std::nullopt;
        nodes.push_back({name, 0, 0});
        if (p)
            edges.push_back({static_cast<NodeIndex>(p - 1), p, 20, Road::None});
    }
    if (!world.enable_economy() || !world.enable_army(ProvinceId(0)))
        return std::nullopt;
    auto graph = ProvinceGraph::build(std::move(nodes), std::move(edges));
    if (!graph)
        return std::nullopt;
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    std::array<Terrain, kDistricts> terrain;
    terrain.fill(Terrain::Plain);
    auto routes = Routes::build(
        world, std::make_shared<const ProvinceGraph>(std::move(graph).value()), terrain, *config.army_rules);
    if (!routes)
        return std::nullopt;
    config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
    for (NodeIndex p = 0; p < kDistricts; ++p) {
        // Enabling the economy seeded the province's 100,000 people as peasants.
        // Replace all productive groups so this is a shortage, not a replenishment day.
        (void)world.set_group_size(ProvinceId(p), economy::Group::Peasants, 0);
        (void)world.set_group_size(ProvinceId(p), economy::Group::Townsfolk, 2000);
        (void)world.set_group_size(ProvinceId(p), economy::Group::Cossacks, 0);
        Army unit;
        unit.tag = ArmyTag::Regular;
        unit.owner_kind = OwnerKind::Dynasty;
        unit.owner = houses[p % houses.size()];
        unit.pos_kind = PosKind::InProvince;
        unit.province = unit.home = ProvinceId(p);
        unit.comp = {2000, 700, 300, 0};
        unit.quality = 55;
        unit.morale_x100 = 8000;
        unit.supply_x100 = 5000;
        unit.raised_on = kStart;
        if (!world.create_army(unit))
            return std::nullopt;
    }
    for (const auto& unit : world.army().armies) {
        const auto forecast =
            supply_forecast(world, *config.army_rules, *config.army_routes, unit.id, unit.province);
        if (!forecast || forecast->pool.shortage_pm <= 0 || forecast->next.supply_x100 >= unit.supply_x100 ||
            forecast->next.morale_x100 >= unit.morale_x100)
            return std::nullopt;
        auto after = unit;
        for (std::size_t k = 0; k < kBranchCount; ++k) {
            if (unit.comp[k] && !forecast->next.losses[k])
                return std::nullopt;
            after.comp[k] -= forecast->next.losses[k];
        }
        after.supply_x100 = forecast->next.supply_x100;
        after.morale_x100 = forecast->next.morale_x100;
        expected.push_back(after);
    }
    Simulation sim(std::move(world), std::move(config));
    install_army_supply_system(sim);
    (void)sim.tick();
    if (sim.pending_internal().size() != kDistricts)
        return std::nullopt;
    return sim;
}

void army_supply_day(benchmark::State& state) {
    std::vector<Army> expected;
    auto fixture = supply_campaign(expected);
    if (!fixture) {
        state.SkipWithError("invalid supply fixture");
        return;
    }
    auto& sim = *fixture;
    const auto base = sim.world();
    const auto queued = sim.pending_internal();
    const std::vector<Command> pending(queued.begin(), queued.end());
    for (auto _ : state) {
        state.PauseTiming();
        sim.restore_state(base, pending);
        state.ResumeTiming();
        const auto& day = sim.tick();
        state.PauseTiming();
        const auto& rows = sim.world().army().armies;
        const bool ok = day.internal_commands.applied == kDistricts && day.internal_commands.rejected == 0 &&
                        sim.pending_internal().size() == kDistricts && rows.size() == kDistricts &&
                        std::ranges::equal(rows, expected);
        state.ResumeTiming();
        if (!ok) {
            state.SkipWithError("incomplete daily supply processing");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * kDistricts);
    state.SetLabel("100 occupied provinces, hunger and branch losses");
}

BENCHMARK(army_supply_day)->Name("sim.army_supply_day")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
