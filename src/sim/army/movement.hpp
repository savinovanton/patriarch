#pragma once

#include "pat/sim/army/commands.hpp"

#include <span>
#include <vector>

namespace pat::sim {
struct LoggedCommand;
}

namespace pat::sim::army::movement {
/// Convert accepted arrivals to onward steps only once all moving armies have landed.
[[nodiscard]] std::vector<Command>
arrival_departures(const World&, const CommandContent&, std::span<const LoggedCommand>);
/// Shared with the older muster orders, including their stable denial ids.
[[nodiscard]] Denials check_actor(const World&, DynastyId, ArmyId);
[[nodiscard]] const ArmyRules& rules_of(const CommandContent&);
}  // namespace pat::sim::army::movement
