#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/events/state.hpp"
#include "pat/sim/simulation.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>

namespace pat::tools {

using OutcomeCounts = std::array<std::uint64_t, sim::events::kLastHistoryOutcome + 1>;

struct ModalCounts {
    std::uint64_t offered = 0;
    std::uint64_t meaningful = 0;
    std::uint64_t critical = 0;
};

struct EventSample {
    std::uint64_t seed = 0;
    int days = 0;
    std::map<sim::events::EventKey, OutcomeCounts> events;
    std::map<std::pair<int, int>, ModalCounts> months;
};

/// Observe every daily tick. The history sequence detects data loss even within a busy single tick.
/// A player sample presents only the first pending modal and submits its first available option as the house.
[[nodiscard]] core::Result<EventSample>
observe_events(sim::Simulation& simulation, int years, std::uint64_t seed, sim::DynastyId player);

void print_event_statistics(const sim::events::EventSet& events,
                            std::span<const EventSample> samples,
                            int years,
                            std::uint64_t spam_per_century,
                            const std::string& player,
                            const std::string& roster);

}  // namespace pat::tools
