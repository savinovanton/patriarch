#pragma once

#include "pat/core/bytes.hpp"
#include "pat/sim/command.hpp"

#include <concepts>

namespace pat::sim::ai {

template <class C>
concept FrameworkCommand = std::same_as<C, cmd::ConfigureAgent> || std::same_as<C, cmd::AgentDeliberated> ||
                           std::same_as<C, cmd::AgentCommandRejected> || std::same_as<C, cmd::SetAgentTier> ||
                           std::same_as<C, cmd::SetAiOptions> || std::same_as<C, cmd::AdjustAgentGoal>;

enum class Denial : std::uint16_t {
    NotSystem = 1,
    AiDisabled,
    NoSuchDynasty,
    NoAgent,
    PlayerHouseNotAllowed,
    KindReserved,
    BadEnum,
    TierOutOfRange,
    ArchetypeUnknown,
    DifficultyLocked,
    TableFull,
    BadDue,
    ApOverCap,
    FrameMismatch,
    BiasOutOfRange
};

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const FrameworkCommand auto& command,
                                                                const CommandContent& content);
void apply_command(World& world, const FrameworkCommand auto& command, const CommandContent& content);
void write_command(core::ByteWriter& out, const FrameworkCommand auto& command);
[[nodiscard]] bool read_command(core::ByteReader& in, CommandType type, CommandPayload& payload);

}  // namespace pat::sim::ai
