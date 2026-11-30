#pragma once

#include "pat/sim/command.hpp"

#include <memory>
#include <optional>

namespace pat::sim {
class Simulation;
inline constexpr StandingReason kStandingReasonDisputeMonthly = 203;
inline constexpr StandingReason kStandingReasonDisputeResolved = 204;
inline constexpr StandingReason kStandingReasonFemaleHead = 208;
inline constexpr OpinionReason kOpinionReasonDisputeLoser = 203;

/// Translates a pure policy result into a command without changing the world.
[[nodiscard]] std::optional<Command>
succession_step(const World& world, DynastyId dynasty, const SuccessionResult& result);
[[nodiscard]] core::Result<void, CommandError>
validate_succession_step(const World& world, const SuccessionRules& rules, const cmd::Succeed& command);
[[nodiscard]] core::Result<void, CommandError> validate_succession_step(
    const World& world, const SuccessionRules& rules, const cmd::OpenSuccessionDispute& command);
[[nodiscard]] core::Result<void, CommandError> validate_succession_step(
    const World& world, const SuccessionRules& rules, const cmd::ResolveSuccessionDispute& command);
void apply_succession_step(World& world, const SuccessionRules& rules, const cmd::Succeed& command);
void apply_succession_step(World& world,
                           const SuccessionRules& rules,
                           const cmd::OpenSuccessionDispute& command);
void apply_succession_step(World& world,
                           const SuccessionRules& rules,
                           const cmd::ResolveSuccessionDispute& command);

/// Installs the E8 law policy, daily regency checks and monthly disputes. Call before the first tick.
void install_succession_systems(Simulation& simulation, std::shared_ptr<const SuccessionRules> rules = {});
}  // namespace pat::sim
