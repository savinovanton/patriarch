#include "pat/sim/court_rules.hpp"
#include "pat/sim/crisis/plot.hpp"
#include "pat/sim/simulation.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace pat::bench {
namespace {

using namespace sim;
using namespace sim::crisis;

constexpr auto kStart = Date::from_ymd(1703, 5, 20);
constexpr int kDaysPerWeek = 7;

CharacterId person(World& world, DynastyId house, int birth_year, CharacterId father = {}) {
    CharacterInit init;
    init.dynasty = house;
    init.father = father;
    init.birth_date = Date::from_ymd(birth_year, 1, 1);
    return world.create_character(init);
}

std::optional<Simulation> full_plot_week() {
    World world{kStart, 413};
    if (!world.enable_dynasty_mode()) {
        return std::nullopt;
    }
    const auto crown = world.create_dynasty(core::StringId{1});
    const auto sovereign = person(world, crown, 1650);
    const auto candidate = person(world, crown, 1675, sovereign);
    Realm realm;
    realm.enabled = 1;
    realm.throne_house = realm.line_house = crown;
    realm.emperor = sovereign;
    realm.reign_start = kStart - 365;
    realm.stability_x100 = 7500;
    if (!world.set_dynasty_head(crown, sovereign) || !world.set_crisis_realm(realm)) {
        return std::nullopt;
    }

    std::vector<Command> orders;
    orders.reserve(kMaxPlotMembers);
    for (std::size_t row = 0; row < kMaxPlots; ++row) {
        const auto plot = static_cast<PlotId>(row + 1);
        const auto house = world.create_dynasty(core::StringId{static_cast<std::uint32_t>(row + 2)});
        const auto organizer = person(world, house, 1670);
        if (!world.set_dynasty_head(house, organizer)) {
            return std::nullopt;
        }
        orders.push_back({house, cmd::StartPlot{PlotKind::ChangeSovereign, candidate, sovereign, organizer}});
        for (std::size_t member = 1; member < kMaxMembersPerPlot; ++member) {
            const auto ally = person(world, house, 1675);
            orders.push_back({house, cmd::JoinPlot{plot, house, ally}});
        }
    }

    auto rules = std::make_shared<CrisisRules>(CrisisRules::defaults());
    // Keep every plot alive over the window while still taking the weekly RNG draw and update path.
    rules->balance.plot_detect_base = 0;
    rules->balance.plot_detect_member = 0;
    rules->balance.plot_detect_age = 0;
    rules->balance.plot_exposure_member_div = 100;
    Simulation simulation(std::move(world));
    simulation.set_crisis_content(rules);
    simulation.set_court_content(std::make_shared<const CourtRules>(CourtRules::defaults()));
    simulation.add_system(make_plot_system(rules));
    for (const Command& order : orders) {
        if (!simulation.submit(order)) {
            return std::nullopt;
        }
    }
    // This untimed tick also primes the deferred weekly orders for the first measured day.
    const auto& crisis = simulation.world().crisis();
    if (simulation.tick().external_commands.applied != orders.size() || crisis.plots.size() != kMaxPlots ||
        crisis.members.size() != kMaxPlotMembers || simulation.pending_internal().empty()) {
        return std::nullopt;
    }
    return std::optional<Simulation>{std::move(simulation)};
}

bool updated_all_plots(const Simulation& simulation, std::size_t pending_count) {
    if (simulation.world().crisis().plots.size() != kMaxPlots ||
        simulation.world().crisis().members.size() != kMaxPlotMembers ||
        simulation.pending_internal().size() != pending_count) {
        return false;
    }
    std::array<bool, kMaxPlots> updated{};
    for (const LoggedCommand& entry : simulation.command_log().entries()) {
        const auto* order = std::get_if<cmd::AdvancePlot>(&entry.command.payload);
        if (!entry.accepted() || entry.source != CommandSource::Internal || !order ||
            order->step != cmd::AdvancePlot::kWeekly || order->plot == 0 || order->plot > updated.size() ||
            updated[order->plot - 1]) {
            return false;
        }
        updated[order->plot - 1] = true;
    }
    return std::ranges::all_of(updated, [](bool seen) { return seen; });
}

void crisis_plot_week(benchmark::State& state) {
    auto fixture = full_plot_week();
    if (!fixture) {
        state.SkipWithError("could not initialize 20 plots and 240 members through commands");
        return;
    }
    auto& simulation = *fixture;
    const auto base = simulation.world();
    const auto queued = simulation.pending_internal();
    const std::vector<Command> pending(queued.begin(), queued.end());
    std::int64_t weeks = 0;
    for (auto _ : state) {
        state.PauseTiming();
        simulation.restore_state(base, pending);
        state.ResumeTiming();
        simulation.run_days(kDaysPerWeek);
        state.PauseTiming();
        const bool complete = updated_all_plots(simulation, pending.size());
        state.ResumeTiming();
        if (!complete) {
            state.SkipWithError("seven ticks did not preserve the full load and apply one update per plot");
            break;
        }
        ++weeks;
    }
    state.SetItemsProcessed(weeks * static_cast<std::int64_t>(kMaxPlots));
}

BENCHMARK(crisis_plot_week)->Name("sim.crisis_plot_week")->UseRealTime()->Unit(benchmark::kMillisecond);

}  // namespace
}  // namespace pat::bench
