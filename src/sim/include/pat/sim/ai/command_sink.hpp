#pragma once

#include "pat/sim/ai/agent.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/system.hpp"

#include <span>

namespace pat::sim::ai::runtime {
struct Reservation {
    ObjKind kind = ObjKind::None;
    std::uint64_t id = 0;
    bool operator==(const Reservation&) const = default;
};
struct TickReservations {
    std::vector<Reservation> resources;
};
enum class EmitResult { Issued, Reserved, Rejected };
class CommandSink {
public:
    CommandSink(const World& world,
                DynastyId actor,
                const CommandContent& content,
                TickReservations& reservations,
                std::vector<Command>& commands,
                DecisionLogWriter& log)
        : world_(world), actor_(actor), content_(content), reservations_(reservations), commands_(commands),
          log_(log) {}
    [[nodiscard]] EmitResult emit(CommandPayload payload,
                                  std::uint8_t goal = 0,
                                  std::uint64_t object = 0,
                                  std::span<const Reservation> extra = {});
    [[nodiscard]] std::uint32_t emit_rejected() const { return rejected_; }
    [[nodiscard]] std::uint8_t issued() const { return issued_; }

private:
    const World& world_;
    DynastyId actor_;
    const CommandContent& content_;
    TickReservations& reservations_;
    std::vector<Command>& commands_;
    DecisionLogWriter& log_;
    std::uint32_t rejected_ = 0;
    std::uint8_t issued_ = 0;
};

/// Called once at the beginning of an AI tick, after the boundary processed last tick's emissions.
/// Only failed Internal commands of managed houses can be AI races. Journal metadata is persisted.
void queue_command_rejections(const World& world, TickContext& tick);

/// Runs only the explicitly selected agents, in deterministic reservation order. Selecting due agents,
/// replenishing AP and resuming a budgeted pass belongs to E17-T05, not this lifecycle adapter.
void run_passes(const World& snapshot,
                std::span<const DynastyId> selected,
                AgentRegistry& registry,
                const AiRules& rules,
                const CommandContent& content,
                TickContext& tick);
}  // namespace pat::sim::ai::runtime
