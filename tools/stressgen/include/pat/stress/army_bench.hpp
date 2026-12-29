#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/simulation.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace pat::stress {

struct ArmyBenchOptions {
    std::uint32_t armies = 300;  ///< 30..300, divisible by three: two stationary per marching army
    std::uint32_t days = 14;     ///< 1..14 consecutive ordinary July days; no monthly boundary
    std::uint64_t seed = 666;
};

struct ArmySectionSizes {
    std::array<std::size_t, 8> payload{};  ///< Actual serialized bodies of sections 96..103
    std::size_t payload_bytes = 0;
    std::size_t framed_bytes = 0;  ///< Bodies plus their section headers
};

struct ArmyDayWork {
    std::size_t applied = 0;
    std::size_t arrivals = 0;
    std::size_t departures = 0;
    std::size_t pending_marches = 0;
    std::size_t pending_supply_batches = 0;
    std::size_t pending_supply_rows = 0;
};

/// Deterministic production-system fixture, primed by one untimed day. No clocks are read.
[[nodiscard]] core::Result<sim::Simulation> make_army_bench_simulation(const ArmyBenchOptions& options);
/// Validate the completed day and its next deferred work. No clocks are read.
[[nodiscard]] core::Result<ArmyDayWork> inspect_army_bench_day(const sim::Simulation& simulation,
                                                               const sim::TickReport& report,
                                                               const ArmyBenchOptions& options);
/// Uses World::save_state and the common section reader, never sizeof or a hand-written row estimate.
[[nodiscard]] core::Result<ArmySectionSizes> army_section_sizes(const sim::World& world);
/// Times only tick(), once per consecutive day; setup, validation and serialization are excluded.
[[nodiscard]] core::Result<std::string> run_army_bench(const ArmyBenchOptions& options);

}  // namespace pat::stress
