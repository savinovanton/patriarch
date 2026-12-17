#pragma once

#include "pat/sim/crisis/tables.hpp"

#include <cstdint>

namespace pat::sim {
class World;
struct CommandContent;

namespace economy {
class Breakdown;
}

namespace crisis {
struct CrisisRules;

struct ClaimStrength {
    std::int32_t strength_x100 = 0;
    bool blood = false;
    bool marriage = false;
    bool force = false;
    std::uint32_t rank = 0;  ///< One-based in the E8 succession order; zero if absent.
};

/// Guard access contributed by a living plot's members, capped by the realm's guard control.
[[nodiscard]] std::int32_t plot_guard_pull_x100(const World& world, PlotId plot, const CrisisRules& rules);

/// Living candidate with a house and no tonsure or disinheritance; E8 supplies regency for a minor.
[[nodiscard]] bool eligible_claimant(const World& world, CharacterId claimant);

/// Pure evaluation. The predecessor may be archived, or invalid in a vacancy with no known sovereign.
/// Basis flags describe personal eligibility and grounds; the command handles timing and claim limits.
/// Weighted houses are the non-extinct members of the E10 court parties.
[[nodiscard]] ClaimStrength claim_strength(const World& world,
                                           CharacterId claimant,
                                           CharacterId predecessor,
                                           const CommandContent& content,
                                           economy::Breakdown* explanation = nullptr);
}  // namespace crisis
}  // namespace pat::sim
