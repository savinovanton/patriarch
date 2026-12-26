#pragma once

#include "pat/sim/command.hpp"

namespace pat::sim::game {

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
