#include "pat/stress/army_bench.hpp"

#include "pat/core/bytes.hpp"
#include "pat/sim/army/invariants.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/systems.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "save_sections.hpp"

namespace pat::stress {
namespace {

using namespace sim;
using namespace sim::army;

constexpr auto kStart = Date::from_ymd(1703, 7, 1);
constexpr std::size_t kArrivalCohorts = 7;
constexpr std::size_t kMilitaryBudget = 40 * 1024;
constexpr double kDailyBudgetMs = 1.5;

core::Result<void> validate_options(const ArmyBenchOptions& options) {
    if (options.armies < 30 || options.armies > kMaxArmies || options.armies % 3 != 0) {
        return core::Result<void>::err({1, "--army-bench --armies must be 30..300 and divisible by 3"});
    }
    if (options.days == 0 || options.days > 14) {
        return core::Result<void>::err({1, "--army-bench --bench-days must be 1..14"});
    }
    return core::Result<void>::ok();
}

core::Result<void> valid_world(const Simulation& simulation) {
    const auto structural = simulation.world().check_invariants();
    if (!structural.empty()) {
        return core::Result<void>::err({1, structural.front()});
    }
    const auto military =
        check_army_invariants(simulation.world(), *simulation.army_rules(), simulation.army_routes().get());
    if (!military.empty()) {
        return core::Result<void>::err({1, military.front()});
    }
    return core::Result<void>::ok();
}

}  // namespace

core::Result<Simulation> make_army_bench_simulation(const ArmyBenchOptions& options) {
    using Result = core::Result<Simulation>;
    if (const auto checked = validate_options(options); !checked) {
        return Result::err(checked.error());
    }
    const auto districts = options.armies / 3;
    const auto house_count = (options.armies + 4) / 5;
    World world(kStart, options.seed);
    if (!world.enable_dynasty_mode()) {
        return Result::err({1, "could not enable the army fixture's dynasty mode"});
    }
    std::vector<DynastyId> houses;
    for (std::uint32_t n = 0; n < house_count; ++n) {
        const auto id = world.create_dynasty(core::StringId(n + 1));
        if (!id.valid()) {
            return Result::err({1, "could not create the army fixture's houses"});
        }
        houses.push_back(id);
    }
    std::vector<GraphNode> nodes;
    std::vector<GraphEdge> edges;
    for (std::uint32_t p = 0; p < districts; ++p) {
        const core::StringId name(100 + p);
        if (world.create_province(name, {}, core::Fixed32::from_int(100)) != ProvinceId(p)) {
            return Result::err({1, "could not create the army fixture's provinces"});
        }
        nodes.push_back({name, 0, 0});
        edges.push_back(
            {static_cast<NodeIndex>(p), static_cast<NodeIndex>((p + 1) % districts), 140, Road::None});
    }
    if (!world.enable_economy() || !world.enable_army(ProvinceId(0))) {
        return Result::err({1, "could not enable the army fixture's economy and army state"});
    }
    for (std::uint32_t p = 0; p < districts; ++p) {
        // The supply benchmark's shortage population and mixed regular composition. Crown land
        // permits passage for every house; houses still own at most five armies each.
        if (!world.set_province_owner_kind(ProvinceId(p), economy::OwnerKind::Crown) ||
            world.set_group_size(ProvinceId(p), economy::Group::Peasants, 0) != 0 ||
            world.set_group_size(ProvinceId(p), economy::Group::Townsfolk, 2000) != 2000 ||
            world.set_group_size(ProvinceId(p), economy::Group::Cossacks, 0) != 0) {
            return Result::err({1, "could not configure the army fixture's supply population"});
        }
    }
    auto graph = ProvinceGraph::build(std::move(nodes), std::move(edges));
    if (!graph) {
        return Result::err({1, std::string(graph_issue_name(graph.error().issue))});
    }
    SimulationConfig config;
    config.army_rules = std::make_shared<const ArmyRules>(ArmyRules::defaults());
    const std::vector<Terrain> terrain(districts, Terrain::Plain);
    auto routes = Routes::build(
        world, std::make_shared<const ProvinceGraph>(std::move(graph).value()), terrain, *config.army_rules);
    if (!routes) {
        return Result::err(routes.error());
    }
    config.army_routes = std::make_shared<const Routes>(std::move(routes).value());
    for (std::uint32_t n = 0; n < options.armies; ++n) {
        const auto p = n % districts;
        const bool moving = n >= districts * 2;
        Army row;
        row.owner_kind = OwnerKind::Dynasty;
        row.owner = houses[n % houses.size()];
        row.tag = ArmyTag::Regular;
        row.pos_kind = moving ? PosKind::OnEdge : PosKind::InProvince;
        row.province = row.home = ProvinceId(p);
        row.comp = {2000, 700, 300, 0};
        row.quality = 55;
        row.morale_x100 = 8000;
        row.supply_x100 = moving ? 10000 : 5000;
        row.raised_on = kStart - 14;
        if (moving) {
            row.to = ProvinceId((p + 1) % districts);
            row.arrive_on = kStart + 2 + static_cast<int>(p % kArrivalCohorts);
        }
        const auto id = world.create_army(row);
        if (!id) {
            return Result::err({1, "could not create the army fixture's regular armies"});
        }
        if (moving) {
            // Same consumed-prefix representation as army_move_bench: the active edge ends at
            // path[0], followed by three legal edges, sufficient for the whole measurement window.
            Orders queue;
            queue.army = *id;
            queue.count = 1;
            queue.items[0] = {OrderKind::Move, ProvinceId((p + 4) % districts)};
            queue.path_len = 4;
            queue.path_pos = 1;
            for (std::size_t step = 0; step < queue.path_len; ++step) {
                queue.path[step] = static_cast<std::uint16_t>((p + step + 1) % districts);
            }
            if (!world.set_army_orders(queue)) {
                return Result::err({1, "could not configure the army fixture's continuation routes"});
            }
        }
    }
    Simulation simulation(std::move(world), std::move(config));
    install_army_systems(simulation);
    if (const auto checked = valid_world(simulation); !checked) {
        return Result::err(checked.error());
    }
    // Prime the real deferred queue, as the existing movement/supply benchmarks do. The first
    // measured day both applies yesterday's work and produces tomorrow's work.
    const auto& prime = simulation.tick();
    if (prime.internal_commands.rejected != 0 || prime.external_commands.rejected != 0 ||
        simulation.pending_internal().empty()) {
        return Result::err({1, "could not prime the army fixture's deferred military work"});
    }
    return Result::ok(std::move(simulation));
}

core::Result<ArmyDayWork> inspect_army_bench_day(const Simulation& simulation,
                                                 const TickReport& report,
                                                 const ArmyBenchOptions& options) {
    using Result = core::Result<ArmyDayWork>;
    if (const auto checked = validate_options(options); !checked) {
        return Result::err(checked.error());
    }
    const auto districts = options.armies / 3;
    const auto& world = simulation.world();
    if (world.today() < kStart + 2 || world.today() > kStart + 15 ||
        world.army().armies.size() != options.armies || world.army_index().moving.size() != districts ||
        world.army_index().by_province.size() != districts * 2 || !world.army_index().contested.empty() ||
        report.internal_commands.applied == 0 || report.internal_commands.rejected != 0 ||
        report.external_commands.applied != 0 || report.external_commands.rejected != 0 ||
        report.over_budget) {
        return Result::err({1, "army load lost its ordinary-day population or rejected a command"});
    }
    constexpr std::array<std::string_view, 10> names{"army.commanders",
                                                     "army.muster",
                                                     "army.rebels",
                                                     "army.move",
                                                     "army.battle",
                                                     "army.supply",
                                                     "army.siege",
                                                     "army.upkeep",
                                                     "army.front.return",
                                                     "army.front"};
    if (report.systems.size() != names.size()) {
        return Result::err({1, "army load must install exactly the production military systems"});
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        const auto& system = report.systems[i];
        if (system.name != names[i] || (system.cadence == Cadence::Daily && !system.ran)) {
            return Result::err({1, "army load did not run every daily production military system"});
        }
    }
    ArmyDayWork work;
    work.applied = report.internal_commands.applied;
    for (const auto& entry : simulation.command_log().entries()) {
        if (entry.date == world.today()) {
            if (!entry.accepted()) {
                return Result::err({1, "army load contains a rejected military command"});
            }
            if (const auto* step = std::get_if<cmd::StepArmy>(&entry.command.payload)) {
                work.arrivals += step->kind == cmd::ArmyStepKind::Arrive ? 1U : 0U;
                work.departures += step->kind == cmd::ArmyStepKind::Depart ? 1U : 0U;
            }
        }
    }
    for (const auto& command : simulation.pending_internal()) {
        if (std::holds_alternative<cmd::StepArmy>(command.payload)) {
            ++work.pending_marches;
        } else if (const auto* supply = std::get_if<cmd::ApplyArmyAttrition>(&command.payload);
                   supply && supply->reason == cmd::AttritionReason::Supply) {
            ++work.pending_supply_batches;
            work.pending_supply_rows += supply->entries.size();
        } else {
            return Result::err({1, "army load emitted an unexpected ordinary-day command"});
        }
    }
    if (work.pending_marches != districts || work.pending_supply_batches != districts ||
        work.pending_supply_rows != districts * 2) {
        return Result::err({1, "army load must retain nonempty movement and supply work in every province"});
    }
    if (const auto checked = valid_world(simulation); !checked) {
        return Result::err(checked.error());
    }
    return Result::ok(work);
}

core::Result<ArmySectionSizes> army_section_sizes(const World& world) {
    core::ByteWriter out;
    world.save_state(out);
    const auto layout = save_tools::locate_sections(out.data());
    if (!layout || layout->end != out.size()) {
        return core::Result<ArmySectionSizes>::err({1, "could not read serialized world sections"});
    }
    ArmySectionSizes sizes;
    for (const auto& section : layout->rows) {
        if (section.id >= 96 && section.id <= 103) {
            sizes.payload[section.id - 96] = section.body.size();
            sizes.payload_bytes += section.body.size();
            sizes.framed_bytes += section.body.size() + section.header_bytes;
        }
    }
    return core::Result<ArmySectionSizes>::ok(sizes);
}

core::Result<std::string> run_army_bench(const ArmyBenchOptions& options) {
    using Result = core::Result<std::string>;
    auto fixture = make_army_bench_simulation(options);
    if (!fixture) {
        return Result::err(fixture.error());
    }
    auto& simulation = fixture.value();
    auto initial = army_section_sizes(simulation.world());
    if (!initial) {
        return Result::err(initial.error());
    }
    auto peak = initial.value();
    std::vector<double> samples;
    samples.reserve(options.days);
    ArmyDayWork total;
    for (std::uint32_t day = 0; day < options.days; ++day) {
        const auto start = std::chrono::steady_clock::now();
        const auto& report = simulation.tick();
        const auto stop = std::chrono::steady_clock::now();
        samples.push_back(std::chrono::duration<double, std::milli>(stop - start).count());
        const auto work = inspect_army_bench_day(simulation, report, options);
        if (!work) {
            return Result::err(work.error());
        }
        total.applied += work.value().applied;
        total.arrivals += work.value().arrivals;
        total.departures += work.value().departures;
        total.pending_marches += work.value().pending_marches;
        total.pending_supply_batches += work.value().pending_supply_batches;
        total.pending_supply_rows += work.value().pending_supply_rows;
        const auto sizes = army_section_sizes(simulation.world());
        if (!sizes) {
            return Result::err(sizes.error());
        }
        if (sizes.value().framed_bytes > peak.framed_bytes) {
            peak = sizes.value();
        }
    }
    double sum = 0;
    for (const auto sample : samples) {
        sum += sample;
    }
    std::ranges::sort(samples);
    const auto mean = sum / static_cast<double>(samples.size());
    const auto p95 = samples[(samples.size() * 95 + 99) / 100 - 1];
    std::string sections = "{";
    for (std::size_t i = 0; i < peak.payload.size(); ++i) {
        sections += std::format("{}\"{}\":{}", i == 0 ? "" : ",", 96 + i, peak.payload[i]);
    }
    sections += "}";
    return Result::ok(std::format(
        "{{\"benchmark\":\"army_daily\",\"seed\":{},\"armies\":{},\"provinces\":{},"
        "\"stationed\":{},\"moving\":{},\"days\":{},\"warmup_days\":1,"
        "\"first_day\":\"1703-07-03\",\"last_day\":\"{}\",\"systems\":10,\"ai\":false,"
        "\"daily_ms\":{{\"mean\":{},\"min\":{},\"p95\":{},\"max\":{},\"budget\":{},"
        "\"mean_within_budget\":{},\"max_within_budget\":{}}},\"commands\":{{\"applied\":{},\"rejected\":0,"
        "\"arrivals\":{},\"departures_and_march_updates\":{},\"next_marches_total\":{},"
        "\"next_supply_batches_total\":{},\"next_supply_rows_total\":{}}},"
        "\"military_sections\":{{\"ids\":\"96..103\",\"peak_payload_bytes\":{},"
        "\"peak_framed_bytes\":{},\"payload_at_peak\":{},\"budget_bytes\":{},"
        "\"within_budget\":{}}},\"world_hash\":\"{:016x}\"}}",
        options.seed,
        options.armies,
        options.armies / 3,
        options.armies / 3 * 2,
        options.armies / 3,
        options.days,
        to_string(simulation.world().today()),
        mean,
        samples.front(),
        p95,
        samples.back(),
        kDailyBudgetMs,
        mean <= kDailyBudgetMs,
        samples.back() <= kDailyBudgetMs,
        total.applied,
        total.arrivals,
        total.departures,
        total.pending_marches,
        total.pending_supply_batches,
        total.pending_supply_rows,
        peak.payload_bytes,
        peak.framed_bytes,
        sections,
        kMilitaryBudget,
        peak.framed_bytes <= kMilitaryBudget,
        simulation.world().compute_hash().total));
}

}  // namespace pat::stress
