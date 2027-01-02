#pragma once

#include "pat/core/arena.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/task_executor.hpp"
#include "pat/sim/work_budget.hpp"
#include "pat/sim/world.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::core {
class Telemetry;
}

namespace pat::sim {

struct OfficeChange;
struct ServantChange;
struct FavorChange;
struct MixedMarriageChange;
struct FeudEventChange;
struct PlotChange;
struct InvestigationChange;
struct AiChange;
struct ArmyArrival;
struct SiegeEndChange;
struct GuardChange;
struct RebelEndChange;
struct FrontStateChange;
struct ArmyChange;

/// How often a system runs (ADR-0002 P2). Heavy per-entity work inside a periodic system should
/// still be spread with the stagger helpers of calendar.hpp.
enum class Cadence : std::uint8_t { Daily, Weekly, Monthly, Quarterly, Yearly };

[[nodiscard]] constexpr bool is_due(Cadence cadence, const TickEvents& events) noexcept {
    switch (cadence) {
        case Cadence::Daily:
            return true;
        case Cadence::Weekly:
            return events.new_week;
        case Cadence::Monthly:
            return events.new_month;
        case Cadence::Quarterly:
            return events.new_quarter;
        case Cadence::Yearly:
            return events.new_year;
    }
    return false;
}

/// Everything a system may use during one tick besides the world itself.
struct TickContext {
    Date date;
    TickEvents events;
    std::int64_t tick_index = 0;           // number of ticks executed so far, including this one
    core::Arena& scratch;                  // per-tick scratch memory, reset before every tick
    WorkBudget& budget;                    // abstract work accounting (see work_budget.hpp)
    TaskExecutor& executor;                // data-parallel loops
    std::vector<Command>& emitted;         // commands for the NEXT tick boundary
    core::Telemetry* telemetry = nullptr;  // Optional observer; never use timings for decisions.
    /// The commands this tick processed (both batches and the fallback head appointments), in log order,
    /// rejected ones included (check LoggedCommand::accepted()). Valid during run() only. E11 reads it.
    std::span<const LoggedCommand> applied_commands{};
    /// Office metadata for E11 whose command indices refer to applied_commands.
    std::span<const OfficeChange> office_changes{};
    /// Servant metadata for E11 whose command indices refer to applied_commands.
    std::span<const ServantChange> servant_changes{};
    /// Threshold crossings use the real change at the command boundary, including clamping.
    std::span<const FavorChange> favor_changes{};
    /// Immutable command content shared by all systems for this tick.
    const CommandContent* content = nullptr;
    /// Wedding-time recipients whose command indices refer to applied_commands.
    std::span<const MixedMarriageChange> mixed_marriages{};
    /// Successful level transitions and mediation at their original positions in the log.
    std::span<const FeudEventChange> feud_changes{};
    std::span<const PlotChange> plot_changes{};
    std::span<const InvestigationChange> investigation_changes{};
    std::span<const AiChange> ai_changes{};
    /// The boundary knows who led a house before a death, including a still disputed succession.
    std::span<const DepartedHead> departed_heads{};
    std::span<const ArmyArrival> army_arrivals{};
    std::span<const SiegeEndChange> siege_ends{};
    std::span<const GuardChange> guard_changes{};
    std::span<const RebelEndChange> rebel_ends{};
    std::span<const FrontStateChange> front_state_changes{};
    std::span<const ArmyChange> army_changes{};
    /// Daily faith drift appends to the same tick-local stream as accepted religious commands.
    std::vector<religion::LogEntry>* religion_changes = nullptr;
    /// A due goal must resolve before events.dispatch reads this day, not one tick later.
    std::array<game::GoalState, game::kGoalSlots> goal_results{};
    std::optional<cmd::EndGame> game_end = {};  ///< Daily result, published before event dispatch.

    /// Queues a command (for example from AI). It is validated and applied at the start of the next
    /// tick, before any system runs, and recorded in the command log as Internal.
    void emit(Command command) { emitted.push_back(std::move(command)); }
};

/// A unit of simulation logic. Systems run in registration order every time they are due.
/// They must be deterministic: no wall-clock time, no global mutable state, randomness only via
/// world.rng() streams, and state changes preferably through commands (emit) or the World API.
class System {
public:
    virtual ~System() = default;

    [[nodiscard]] virtual std::string_view name() const = 0;
    [[nodiscard]] virtual Cadence cadence() const = 0;
    virtual void run(World& world, TickContext& context) = 0;
    /// Called when the world is replaced by a loaded or copied one (Simulation::restore_state), at a tick
    /// boundary: a system that keeps a derived copy of the world drops or rebuilds it here.
    virtual void on_state_restored(const World& world) { (void)world; }
};

}  // namespace pat::sim
