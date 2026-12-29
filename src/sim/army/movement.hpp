#pragma once

#include "pat/sim/army/commands.hpp"

#include <optional>
#include <span>
#include <vector>

namespace pat::sim {
struct LoggedCommand;
}

namespace pat::sim::army::movement {
/// Ordinary marches and forced retreats use the same path edge, terrain and date limits.
[[nodiscard]] std::optional<Date>
edge_arrival(const Routes&, const ArmyRules&, const Army&, ProvinceId to, Date departure);
/// Finish training or post-front rest for both live and projected units.
void complete_preparation(Army&, cmd::ArmyStepKind, const ArmyRules&);
/// The actual end of this leg, including a passage that closed while the army was on the road.
[[nodiscard]] ProvinceId arrival_province(const World&, const Routes&, const Army&);
/// Convert accepted arrivals to onward steps only once all moving armies have landed.
[[nodiscard]] std::vector<Command>
arrival_departures(const World&, const CommandContent&, std::span<const LoggedCommand>);
/// Shared with the older muster orders, including their stable denial ids.
[[nodiscard]] Denials check_actor(const World&, DynastyId, ArmyId, bool issuing_assault = false);
[[nodiscard]] const ArmyRules& rules_of(const CommandContent&);
}  // namespace pat::sim::army::movement
