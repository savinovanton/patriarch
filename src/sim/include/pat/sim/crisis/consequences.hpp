#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis/denunciation.hpp"

#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace pat::sim::crisis {

struct AuthorityBatch;

/// Snapshot only for an accepted outcome. The plot and its membership are erased by the parent order.
struct Settlement {
    Plot plot{};
    std::vector<PlotMember> members{};
    DynastyId informer{};
    DynastyId purge_target{};
    std::int32_t purge_level = 0;
    CoupOutcome outcome = CoupOutcome::PlotExposed;
    std::uint8_t severity = 0;
};

/// The organizer comes first. Multiple relatives incur only one household charge.
[[nodiscard]] std::vector<DynastyId> participating_houses(const Plot& plot,
                                                          std::span<const PlotMember> members);

[[nodiscard]] std::optional<Settlement>
capture_settlement(const World& world, const Command& order, const Disclosure& report);

/// Commands are submitted synchronously against the state left by their predecessors.
using EffectSink = std::function<void(const Command&)>;

void settle_consequences(World& world,
                         const Settlement& snapshot,
                         const CommandContent& content,
                         AuthorityBatch& batch,
                         const EffectSink& submit);
}  // namespace pat::sim::crisis
