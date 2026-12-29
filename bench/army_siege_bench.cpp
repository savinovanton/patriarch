#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace pat::bench {
namespace {
using namespace sim;
using namespace sim::army;
constexpr auto kStart = Date::from_ymd(1703, 7, 1);
constexpr int kDaysPerWeek = 7;

std::optional<Simulation> siege_campaign() {
    World world(kStart, 657);
    if (!world.enable_dynasty_mode())
        return std::nullopt;
    const auto house = world.create_dynasty(core::StringId(1));
    if (!house.valid())
        return std::nullopt;
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    for (NodeIndex p = 0; p < kMaxSieges; ++p) {
        const core::StringId name(100U + p);
        if (world.create_province(name, house, core::Fixed32::from_int(100)) != ProvinceId(p))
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
    const std::vector<Terrain> terrain(kMaxSieges, Terrain::Plain);
    auto routes = Routes::build(
        world, std::make_shared<const ProvinceGraph>(std::move(graph).value()), terrain, *config.army_rules);
    if (!routes)
        return std::nullopt;
    config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
    const CommandContent content{.army = config.army_rules.get(), .army_routes = config.army_routes.get()};
    CommandLog log;
    for (NodeIndex p = 0; p < kMaxSieges; ++p) {
        Fortress fort;
        fort.province = ProvinceId(p);
        fort.level = 2;
        fort.holder = FortHolder::Rebels;
        fort.garrison = fort.garrison_max = 400;
        fort.stores_days = 90;
        if (!world.set_fortress(fort))
            return std::nullopt;
        Army unit;
        unit.tag = ArmyTag::Regular;
        unit.owner_kind = OwnerKind::Dynasty;
        unit.owner = house;
        unit.pos_kind = PosKind::InProvince;
        unit.province = unit.home = ProvinceId(p);
        unit.comp = {2400, 0, 0, 0};
        unit.quality = 55;
        unit.morale_x100 = 8000;
        unit.supply_x100 = 9000;
        unit.raised_on = kStart;
        const auto id = world.create_army(unit);
        if (!id)
            return std::nullopt;
        const Command order{house, cmd::OrderSiege{*id, ProvinceId(p), 1}};
        const auto result = process_commands(world, {&order, 1}, CommandSource::External, log, content);
        if (result.applied != 1 || result.rejected != 0)
            return std::nullopt;
    }
    Simulation simulation(std::move(world), std::move(config));
    install_army_siege_system(simulation);
    // Warm every weekly slot and its command boundary. The measured week then applies
    // exactly one receipt for each legal siege, including the carried pending receipts.
    for (int day = 0; day <= kDaysPerWeek; ++day)
        if (simulation.tick().internal_commands.rejected != 0)
            return std::nullopt;
    if (simulation.world().army().sieges.size() != kMaxSieges ||
        !std::ranges::all_of(simulation.world().army().sieges,
                             [](const Siege& siege) { return siege.last_week != kNoDate; }) ||
        !simulation.world().check_invariants().empty())
        return std::nullopt;
    return simulation;
}

void army_siege_week(benchmark::State& state) {
    auto fixture = siege_campaign();
    if (!fixture) {
        state.SkipWithError("invalid weekly siege fixture");
        return;
    }
    auto& simulation = *fixture;
    const auto base = simulation.world();
    const auto queued = simulation.pending_internal();
    const std::vector<Command> pending(queued.begin(), queued.end());
    for (auto _ : state) {
        state.PauseTiming();
        simulation.restore_state(base, pending);
        std::uint64_t applied = 0, rejected = 0, emitted = 0;
        state.ResumeTiming();
        for (int day = 0; day < kDaysPerWeek; ++day) {
            const auto& turn = simulation.tick();
            applied += turn.internal_commands.applied;
            rejected += turn.internal_commands.rejected;
            emitted += simulation.pending_internal().size();
        }
        state.PauseTiming();
        const auto& result = simulation.world().army();
        bool ok = applied == kMaxSieges && rejected == 0 && emitted == kMaxSieges &&
                  result.sieges.size() == kMaxSieges && result.armies.size() == kMaxSieges &&
                  result.fortresses.size() == kMaxSieges &&
                  simulation.pending_internal().size() == pending.size() &&
                  std::ranges::all_of(simulation.pending_internal(), [](const Command& command) {
                      return std::holds_alternative<cmd::AdvanceSiege>(command.payload);
                  });
        for (std::size_t n = 0; ok && n < kMaxSieges; ++n) {
            const auto& before = base.army().sieges[n];
            const auto& after = result.sieges[n];
            const auto& fort = result.fortresses[n];
            const auto& old_fort = base.army().fortresses[n];
            ok = after.id == before.id && after.last_week == before.last_week + kDaysPerWeek &&
                 after.progress_pm > before.progress_pm && after.losses_besieger > before.losses_besieger &&
                 after.losses_garrison > before.losses_garrison && fort.holder == FortHolder::Rebels &&
                 fort.stores_days + kDaysPerWeek == old_fort.stores_days &&
                 fort.garrison < old_fort.garrison && result.armies[n].size() < base.army().armies[n].size();
        }
        state.ResumeTiming();
        if (!ok) {
            state.SkipWithError("expected 32 weekly siege receipts and applied progress/losses");
            break;
        }
    }
    state.SetItemsProcessed(state.iterations() * kMaxSieges);
    state.counters["sieges"] = static_cast<double>(kMaxSieges);
    state.counters["weekly_receipts"] = static_cast<double>(kMaxSieges);
    state.counters["daily_ticks"] = kDaysPerWeek;
    state.SetLabel(
        "32 live sieges, seven daily slots including receipt validation/application; budget 0.2 ms/week");
}

BENCHMARK(army_siege_week)->Name("sim.army_siege_week")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
