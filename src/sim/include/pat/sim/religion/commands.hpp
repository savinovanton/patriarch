#pragma once

#include "pat/sim/command.hpp"

namespace pat::sim::religion {

// Stable codes in religion-model.md section 14.3 and kDenialTexts.
enum class Denial : std::uint16_t {
    Disabled = 1,
    NoHouse = 2,
    NotAuthorized = 3,
    SameStance = 4,
    TransitionPending = 5,
    Cooldown = 6,
    StanceReserved = 7,
    NoMoney = 8,
    DonationCooldown = 9,
    DonationTooSmall = 10,
    NoCouncil = 11,
    Locked = 12,
    UnknownFaith = 13,
    BadValue = 14,
    InternalOnly = 15
};

[[nodiscard]] core::Result<void, CommandError> deny(Denial code, Rejection reason, Date retry_on = kNoDate);

[[nodiscard]] const ReligionRules& rules_for(const CommandContent& content);
[[nodiscard]] core::Result<void, CommandError> validate_house(
    const World& world, DynastyId actor, DynastyId house, const CommandContent& content, bool internal);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::SetFaithStance& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::SetFaithStance& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::DonateToChurch& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::DonateToChurch& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::AdjustChurchFavor& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::AdjustChurchFavor& command, const CommandContent& content);

[[nodiscard]] core::Result<void, CommandError> validate_command(const World& world,
                                                                DynastyId actor,
                                                                const cmd::ApplyFaithStance& command,
                                                                const CommandContent& content);
void apply_command(World& world, const cmd::ApplyFaithStance& command, const CommandContent& content);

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
