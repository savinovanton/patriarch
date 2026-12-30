#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace pat::bench {
namespace {

using namespace sim;
using namespace sim::army;

constexpr auto kStart = Date::from_ymd(1703, 7, 1);
constexpr std::size_t kCohorts = 6;
constexpr std::size_t kHouses = 60;
constexpr std::size_t kTransitions = kMaxArmies + kMaxArmies / kCohorts;

std::optional<Simulation> moving_armies() {
    World world(kStart, 653);
    if (!world.enable_dynasty_mode()) {
        return std::nullopt;
    }
    std::array<DynastyId, kHouses> houses{};
    for (std::size_t h = 0; h < houses.size(); ++h) {
        houses[h] = world.create_dynasty(core::StringId(static_cast<std::uint32_t>(h + 1)));
        if (!houses[h].valid()) {
            return std::nullopt;
        }
    }
    std::vector<GraphNode> nodes;
    for (std::uint32_t p = 0; p < 3; ++p) {
        const core::StringId name(100 + p);
        if (world.create_province(name, {}, core::Fixed32::from_int(100)) != ProvinceId(p)) {
            return std::nullopt;
        }
        nodes.push_back({name, 0, 0});
    }
    if (!world.enable_economy() || !world.enable_army(ProvinceId(0))) {
        return std::nullopt;
    }
    for (std::uint32_t p = 0; p < 3; ++p) {
        if (!world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown)) {
            return std::nullopt;
        }
    }
    // Seven-day July edges allow six distinct, already marching arrival cohorts.
    auto built = ProvinceGraph::build(std::move(nodes), {{0, 1, 140, Road::None}, {1, 2, 140, Road::None}});
    if (!built) {
        return std::nullopt;
    }
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    const std::array terrain{Terrain::Plain, Terrain::Plain, Terrain::Plain};
    auto routes = Routes::build(
        world, std::make_shared<const ProvinceGraph>(std::move(built).value()), terrain, *config.army_rules);
    if (!routes) {
        return std::nullopt;
    }
    config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
    for (std::size_t n = 0; n < kMaxArmies; ++n) {
        Army row;
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = houses[n % houses.size()];
        row.tag = ArmyTag::Regular;
        row.pos_kind = PosKind::OnEdge;
        row.province = row.home = ProvinceId(0);
        row.to = ProvinceId(1);
        row.arrive_on = kStart + 2 + static_cast<int>(n % kCohorts);
        row.comp = {2000, 0, 0, 0};
        row.quality = 55;
        row.morale_x100 = row.supply_x100 = 10000;
        row.raised_on = kStart - 7;
        const auto id = world.create_army(row);
        if (!id) {
            return std::nullopt;
        }
        Orders queue;
        queue.army = *id;
        queue.count = 1;
        queue.items[0] = {OrderKind::Move, ProvinceId(2)};
        queue.path[0] = 1;
        queue.path[1] = 2;
        queue.path_len = 2;
        queue.path_pos = 1;  // 0->1 is under way; the next unconsumed province is 2.
        if (!world.set_army_orders(queue)) {
            return std::nullopt;
        }
    }
    if (!world.check_invariants().empty()) {
        return std::nullopt;
    }
    Simulation simulation(std::move(world), std::move(config));
    install_army_movement_system(simulation);
    // Untimed: prime 300 deferred march updates, including the first 50 arrivals.
    // Their follow-on departures are generated only after those arrivals are applied.
    simulation.tick();
    if (simulation.pending_internal().size() != kMaxArmies) {
        return std::nullopt;
    }
    return std::optional<Simulation>{std::move(simulation)};
}

bool transitions(std::span<const Command> commands,
                 std::size_t arriving_cohort,
                 std::int32_t supply,
                 bool follow_on_departures) {
    if (commands.size() != (follow_on_departures ? kTransitions : kMaxArmies)) {
        return false;
    }
    std::array<std::uint8_t, kMaxArmies> seen{};
    for (const auto& command : commands) {
        const auto* step = std::get_if<cmd::StepArmy>(&command.payload);
        if (command.actor.valid() || !step || step->army == 0 || step->army > seen.size() ||
            step->supply_x100 != supply) {
            return false;
        }
        const auto index = static_cast<std::size_t>(step->army - 1);
        const auto cohort = index % kCohorts;
        const auto arrival = kStart + 2 + static_cast<int>(cohort);
        std::uint8_t bit = 1;
        if (step->kind == cmd::ArmyStepKind::Arrive) {
            if (cohort != arriving_cohort || step->to != ProvinceId(1) || step->arrive_on != arrival) {
                return false;
            }
        } else if (step->kind == cmd::ArmyStepKind::Depart) {
            const bool next_edge = cohort <= arriving_cohort;
            if (cohort == arriving_cohort) {
                if (!follow_on_departures) {
                    return false;
                }
                bit = 2;
            }
            if (step->to != ProvinceId(next_edge ? 2 : 1) ||
                step->arrive_on != (next_edge ? arrival + 7 : arrival)) {
                return false;
            }
        } else {
            return false;
        }
        if ((seen[index] & bit) != 0) {
            return false;
        }
        seen[index] = static_cast<std::uint8_t>(seen[index] | bit);
    }
    for (std::size_t n = 0; n < seen.size(); ++n) {
        if (seen[n] != (follow_on_departures && n % kCohorts == arriving_cohort ? 3 : 1)) {
            return false;
        }
    }
    return true;
}

bool completed_day(const Simulation& simulation, const TickReport& report) {
    const auto& world = simulation.world();
    if (world.today() != kStart + 2 || world.army().armies.size() != kMaxArmies ||
        world.army_index().moving.size() != kMaxArmies || !world.army_index().by_province.empty() ||
        !world.army_index().contested.empty() || world.army().orders.size() != kMaxArmies ||
        report.internal_commands.applied != kTransitions || report.internal_commands.rejected != 0 ||
        report.external_commands.applied != 0 || report.external_commands.rejected != 0 ||
        report.systems.size() != 1 || report.systems[0].name != "army.move" || !report.systems[0].ran) {
        return false;
    }
    for (const auto& row : world.army().armies) {
        const auto cohort = static_cast<std::size_t>(row.id - 1) % kCohorts;
        const bool arrived = cohort == 0;
        const auto* queue = world.find_army_orders(row.id);
        if (row.pos_kind != PosKind::OnEdge || row.province != ProvinceId(arrived ? 1 : 0) ||
            row.to != ProvinceId(arrived ? 2 : 1) || row.supply_x100 != 9900 ||
            row.arrive_on != kStart + 2 + static_cast<int>(cohort) + (arrived ? 7 : 0) || !queue ||
            queue->count != 1 || queue->items[0] != OrderItem{OrderKind::Move, ProvinceId(2)} ||
            queue->path_len != 2 || queue->path_pos != (arrived ? 2 : 1) || queue->path[0] != 1 ||
            queue->path[1] != 2) {
            return false;
        }
    }
    std::vector<Command> applied;
    applied.reserve(kTransitions);
    for (const auto& entry : simulation.command_log().entries()) {
        if (!entry.accepted() || entry.source != CommandSource::Internal || entry.date != world.today()) {
            return false;
        }
        applied.push_back(entry.command);
    }
    return transitions(applied, 0, 9900, true) && transitions(simulation.pending_internal(), 1, 9800, false);
}

void army_move_day(benchmark::State& state) {
    auto fixture = moving_armies();
    if (!fixture) {
        state.SkipWithError("could not initialize 300 marching armies and their deferred transitions");
        return;
    }
    auto& simulation = *fixture;
    const auto base = simulation.world();
    const auto queued = simulation.pending_internal();
    const std::vector<Command> pending(queued.begin(), queued.end());
    std::int64_t days = 0;
    for (auto _ : state) {
        state.PauseTiming();
        simulation.restore_state(base, pending);
        state.ResumeTiming();
        const auto& report = simulation.tick();
        state.PauseTiming();
        const bool complete = completed_day(simulation, report);
        state.ResumeTiming();
        if (!complete) {
            state.SkipWithError("movement day did not preserve 300 marching armies and exact transitions");
            break;
        }
        ++days;
    }
    state.SetItemsProcessed(days * static_cast<std::int64_t>(kMaxArmies));
    state.SetLabel("300 marching; 50 arrivals and 50 follow-on departures per day");
}

BENCHMARK(army_move_day)->Name("sim.army_move_day")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
