#pragma once

#include "pat/sim/command.hpp"

#include <memory>
#include <optional>

namespace pat::sim {

class System;
inline constexpr std::int32_t kNoteRegencyStarted = 217;
inline constexpr std::int32_t kNoteRegencyEnded = 218;
inline constexpr std::int32_t kNoteRegencyUsurpation = 219;
inline constexpr std::int32_t kNoteRegentDismissed = 223;
inline constexpr std::int32_t kNoteRegencyWardDied = 224;
inline constexpr StandingReason kStandingReasonRegentDismissed = 205;
inline constexpr StandingReason kStandingReasonUsurpation = 206;

[[nodiscard]] std::optional<cmd::AssignRegent>
choose_regent(const World& world, const SuccessionRules& rules, DynastyId dynasty, CharacterId excluded = {});

/// The regent's loyalty to the ward, in points. Imperial regencies have no personal regent.
[[nodiscard]] std::optional<core::Fixed32> regent_loyalty(const World& world, const family::Regency& row);

[[nodiscard]] std::uint16_t regent_risk(const World& world,
                                        const SuccessionRules& rules,
                                        const family::Regency& row,
                                        const TraitCatalog* traits = nullptr,
                                        economy::Breakdown* explain = nullptr);

struct RegentDismissalSupport {
    std::int64_t points = 0;  ///< Raw Q16.16 points.
    bool meets_risk_threshold = false;
};

/// The points tree explains the sum of weighted opinions and loyalty. The risk threshold is separate.
[[nodiscard]] RegentDismissalSupport regent_dismissal_support(const World& world,
                                                              const SuccessionRules& rules,
                                                              const family::Regency& row,
                                                              economy::Breakdown* explain = nullptr);

[[nodiscard]] std::optional<cmd::RegencyEndReason> regency_end_due(const World& world,
                                                                   const family::Regency& row);

[[nodiscard]] core::Result<void, CommandError>
validate_regency_command(const World&, const SuccessionRules&, DynastyId actor, const cmd::AssignRegent&);
[[nodiscard]] core::Result<void, CommandError>
validate_regency_command(const World&, const SuccessionRules&, DynastyId actor, const cmd::DismissRegent&);
[[nodiscard]] core::Result<void, CommandError>
validate_regency_command(const World&, const SuccessionRules&, DynastyId actor, const cmd::RegencyCheck&);

void apply_regency_command(World&, const SuccessionRules&, const cmd::AssignRegent&);
void apply_regency_command(World&, const SuccessionRules&, const cmd::DismissRegent&);
void apply_regency_command(World&, const SuccessionRules&, const cmd::RegencyCheck&);

/// Writes the ward and regent before removing the row. Also used by pre-existing succession steps.
void end_regency(World& world, const family::Regency& row, std::int32_t note = kNoteRegencyEnded);

[[nodiscard]] std::unique_ptr<System> make_regency_system(std::shared_ptr<const SuccessionRules> rules,
                                                          std::shared_ptr<const TraitCatalog> traits);

}  // namespace pat::sim
