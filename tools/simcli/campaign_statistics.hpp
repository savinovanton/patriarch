#pragma once

#include "pat/sim/command_log.hpp"
#include "pat/sim/crisis/tables.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iosfwd>
#include <span>
#include <variant>

namespace pat::sim {
class Simulation;
}

namespace pat::tools {

/// Consecutive days at one boundary. A direct jump from 0 to 100 ends the previous run.
struct BoundaryRun {
    int days = 0;
    int tail = 0;
    int longest = 0;

    void observe(bool at_limit) {
        days += at_limit ? 1 : 0;
        tail = at_limit ? tail + 1 : 0;
        longest = std::max(longest, tail);
    }
};

/// Observes the committed state once per calendar day, including both endpoints.
/// max_phase catches even a short-lived high phase that closed within the same tick.
struct CrisisSample {
    int first_plots = -1;
    int first_window = -1;
    int vacant_days = 0;
    int occupied_window_days = 0;
    std::array<int, sim::crisis::kMaxPhase + 1> phase_days{};
    std::int32_t low = sim::crisis::kMaxPointsX100;
    std::int32_t high = 0;
    BoundaryRun zero{};
    BoundaryRun full{};
    sim::crisis::CoupLogSeq next = 1;
    std::uint64_t attempts = 0;
    std::uint32_t success = 0;
    std::uint32_t partial = 0;
    std::uint32_t failed = 0;
    std::uint32_t exposed = 0;

    // A launch may precede its resolution by a tick or outlive the sample.
    void observe_commands(std::span<const sim::LoggedCommand> entries) {
        for (const auto& entry : entries)
            if (entry.accepted() && std::holds_alternative<sim::cmd::ExecuteCoup>(entry.command.payload))
                ++attempts;
    }

    [[nodiscard]] bool observe(const sim::crisis::State& state, int day) {
        using namespace sim::crisis;
        const auto& realm = state.realm;
        if (!realm.enabled || realm.phase > realm.max_phase || realm.max_phase > kMaxPhase ||
            realm.stability_x100 < 0 || realm.stability_x100 > kMaxPointsX100)
            return false;
        ++phase_days[realm.phase];
        if (first_plots < 0 && realm.max_phase >= 2)
            first_plots = day;
        if (first_window < 0 && realm.max_phase >= kCoupWindowPhase)
            first_window = day;
        if (!realm.emperor.valid())
            ++vacant_days;
        else if (realm.phase == kCoupWindowPhase)
            ++occupied_window_days;
        low = std::min(low, realm.stability_x100);
        high = std::max(high, realm.stability_x100);
        zero.observe(realm.stability_x100 == 0);
        full.observe(realm.stability_x100 == kMaxPointsX100);

        // A 50-year campaign may wrap the ring many times. Never turn a lost record
        // into a zero outcome, and never count an exposed plot as an attempted coup.
        if (realm.next_log_seq != next) {
            for (const auto& entry : state.coup_log) {
                if (entry.seq < next)
                    continue;
                if (entry.seq != next)
                    return false;
                ++next;
                switch (entry.outcome) {
                    case CoupOutcome::Success:
                        ++success;
                        break;
                    case CoupOutcome::Partial:
                        ++partial;
                        break;
                    case CoupOutcome::Failed:
                        ++failed;
                        break;
                    case CoupOutcome::PlotExposed:
                        ++exposed;
                        break;
                    default:
                        return false;
                }
            }
        }
        return next == realm.next_log_seq;
    }
};

/// Advances the real M1 systems, with no external commands after campaign setup.
[[nodiscard]] bool report_campaign_statistics(sim::Simulation& simulation,
                                              sim::Date start,
                                              int years,
                                              std::uint64_t seed,
                                              std::uint64_t content_hash,
                                              std::ostream& out);

}  // namespace pat::tools
