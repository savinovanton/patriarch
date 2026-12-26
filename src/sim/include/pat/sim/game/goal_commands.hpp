#pragma once

#include "pat/sim/command.hpp"

#include <optional>

namespace pat::sim::game {

/// Only the primary sandbox goal allows a player to continue after a win or timeout.
[[nodiscard]] bool sandbox_after_end(GameStatus status, std::uint8_t slot, Goal goal);

/// Daily outcome, evaluated after monthly goal resolutions. No separate state is kept by the system.
[[nodiscard]] std::optional<cmd::EndGame> due_game_end(const World& world, Date deadline);

[[nodiscard]] core::Result<void, CommandError> validate_goal(const World& world,
                                                             DynastyId actor,
                                                             const cmd::SetGoal& command,
                                                             const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_goal(const World& world,
                                                             DynastyId actor,
                                                             const cmd::ChangeGoal& command,
                                                             const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_goal(const World& world,
                                                             DynastyId actor,
                                                             const cmd::ResolveGoal& command,
                                                             const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_goal(const World& world,
                                                             DynastyId actor,
                                                             const cmd::EndGame& command,
                                                             const CommandContent& content);

/// Apply against the same World and command content that passed validation.
void apply_goal(World& world, const cmd::SetGoal& command, const CommandContent& content);
void apply_goal(World& world, const cmd::ChangeGoal& command, const CommandContent& content);
void apply_goal(World& world, const cmd::ResolveGoal& command, const CommandContent& content);
void apply_goal(World& world, const cmd::EndGame& command, const CommandContent& content);

}  // namespace pat::sim::game
