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
enum class EmitResult { Issued, Reserved, Rejected, NoAp, NeedMoreBudget, Stale };
class CommandSink {
public:
    CommandSink(const World& world,
                DynastyId actor,
                const CommandContent& content,
                TickReservations& reservations,
                std::vector<Command>& commands,
                DecisionLogWriter& log,
                std::uint16_t allowance = kMaxAp)
        : world_(world), actor_(actor), content_(content), reservations_(reservations), commands_(commands),
          log_(log), allowance_(allowance) {}
    [[nodiscard]] EmitResult emit(CommandPayload payload,
                                  std::uint8_t goal = 0,
                                  std::uint64_t object = 0,
                                  std::span<const Reservation> extra = {},
                                  bool resumed = false,
                                  bool has_detail = false,
                                  economy::Kopecks payment = 0,
                                  economy::Kopecks reserve = 0);
    [[nodiscard]] std::uint32_t emit_rejected() const { return rejected_; }
    [[nodiscard]] std::uint8_t issued() const { return issued_; }
    [[nodiscard]] std::uint16_t spent() const noexcept { return spent_; }
    [[nodiscard]] std::uint16_t available() const noexcept { return allowance_ - spent_; }

private:
    const World& world_;
    DynastyId actor_;
    const CommandContent& content_;
    TickReservations& reservations_;
    std::vector<Command>& commands_;
    DecisionLogWriter& log_;
    std::uint16_t allowance_;
    std::uint16_t spent_ = 0;
    economy::Kopecks committed_kop_ = 0;
    economy::Kopecks reserve_kop_ = 0;
    std::uint32_t rejected_ = 0;
    std::uint8_t issued_ = 0;
};

/// Called once at the beginning of an AI tick, after the boundary processed last tick's emissions.
/// Only failed Internal commands of managed houses can be AI races. Journal metadata is persisted.
void queue_command_rejections(const World& world, TickContext& tick);

/// Explicit, read-only selection for previews and tests. The daily systems also update carry and RNG.
void run_passes(const World& snapshot,
                std::span<const DynastyId> selected,
                AgentRegistry& registry,
                const AiRules& rules,
                const CommandContent& content,
                TickContext& tick);
}  // namespace pat::sim::ai::runtime
