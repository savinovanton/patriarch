#pragma once

#include "pat/sim/command.hpp"

namespace pat::sim::religion {

// Stable codes in religion-model.md section 14.3 and kDenialTexts.
enum class Denial : std::uint16_t {
    Disabled = 1,
    NotAuthorized = 3,
    Locked = 12,
    UnknownFaith = 13,
    BadValue = 14,
    InternalOnly = 15
};

[[nodiscard]] core::Result<void, CommandError> deny(Denial code, Rejection reason);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::AdjustFaithShare& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::AdjustFaithShare& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::SetChurchPolicy& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::SetChurchPolicy& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::AdjustChurchState& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::AdjustChurchState& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::AdvanceChurchHead& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::AdvanceChurchHead& command, const CommandContent& content);

}  // namespace pat::sim::religion
