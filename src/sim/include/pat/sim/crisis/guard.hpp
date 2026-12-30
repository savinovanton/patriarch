#pragma once

#include "pat/sim/command.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <optional>
#include <span>

namespace pat::sim {
struct OfficeDef;
}

namespace pat::sim::crisis {

[[nodiscard]] const OfficeDef* capital_guard_office(const CourtRules& court);

/// Snapshot in hundredths. Pass the current shift for a tooltip, or the projected shift for a command.
[[nodiscard]] std::int32_t calculate_guard_control(const World& world,
                                                   const CourtRules& court,
                                                   const CrisisRules& rules,
                                                   std::int32_t shift_x100,
                                                   economy::Breakdown* explanation = nullptr,
                                                   const army::ArmyRules* military = nullptr);

/// Internal hook for a bribe or a capital move. Pass preceding commands from the same batch.
[[nodiscard]] cmd::SetGuardControl adjust_guard_control(const World& world,
                                                        const CourtRules& court,
                                                        const CrisisRules& rules,
                                                        std::int32_t delta_x100,
                                                        std::span<const Command> earlier = {},
                                                        const army::ArmyRules* military = nullptr);

/// Decays the projected shift once and returns a command when the snapshot changes.
[[nodiscard]] std::optional<cmd::SetGuardControl>
monthly_guard_control(const World& world,
                      const CourtRules& court,
                      const CrisisRules& rules,
                      std::span<const Command> earlier = {},
                      const army::ArmyRules* military = nullptr);

[[nodiscard]] core::Result<void, CommandError>
validate_realm_command(const World& world, DynastyId actor, const cmd::SetGuardControl& command);
void apply_realm_command(World& world, const cmd::SetGuardControl& command);

}  // namespace pat::sim::crisis
