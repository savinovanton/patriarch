#pragma once

#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/emperor.hpp"

namespace pat::sim::crisis {

inline constexpr std::uint8_t kCoupTransfer = 3;
inline constexpr std::uint8_t kAnchorTransfer = 4;

/// Shared by succession, the event iterator and the throne window.
[[nodiscard]] bool active_claim(const World& world, const Claim& claim);

[[nodiscard]] CharacterId throne_predecessor(const World& world);
/// Number of active rivals at or above the heir's score plus the signed margin in points.
[[nodiscard]] std::int32_t
rival_count(const World&, CharacterId heir, const CommandContent&, std::int32_t margin);
/// Strongest active claim by strength, succession rank and id. No fallback nomination.
[[nodiscard]] CharacterId
leading_claimant(const World& world, const CommandContent& content, DynastyId viewer = {});
[[nodiscard]] ClaimBasis automatic_basis(const World& world, CharacterId claimant);
[[nodiscard]] std::vector<Command>
throne_followups(const World&, const cmd::TransferThrone&, const CommandContent&);
[[nodiscard]] bool
claim_slot_available(const World& world, DynastyId house, const CrisisRules& rules, std::size_t pending = 0);
[[nodiscard]] core::Result<void, CommandError>
validate_claim(const World&, DynastyId, const cmd::PressClaim&, const CommandContent&);
void apply_claim(World&, DynastyId, const cmd::PressClaim&, const CommandContent&);
[[nodiscard]] bool open_claim(const World& world);
[[nodiscard]] core::Result<void, CommandError>
validate_claim(const World&, DynastyId, const cmd::WithdrawClaim&, const CommandContent&);
void apply_claim(World&, DynastyId, const cmd::WithdrawClaim&, const CommandContent&);
[[nodiscard]] core::Result<void, CommandError>
validate_claim(const World&, DynastyId, const cmd::SupportClaim&, const CommandContent&);
void apply_claim(World&, DynastyId, const cmd::SupportClaim&, const CommandContent&);

[[nodiscard]] core::Result<void, CommandError> validate_transfer(const World&,
                                                                 DynastyId,
                                                                 const cmd::TransferThrone&,
                                                                 const CommandContent&,
                                                                 cmd::TransferThrone* settled = nullptr);
void apply_transfer(World&, const cmd::TransferThrone&, const CommandContent&);

/// Installs the T07 health system with the T08 handoff and the daily claims/interregnum pass.
/// Register before the monthly crisis system. Uses the simulation's existing E8 rules.
void install_throne_system(Simulation& simulation, std::shared_ptr<const CrisisRules> rules);

}  // namespace pat::sim::crisis
