#pragma once

#include "pat/sim/crisis/tables.hpp"

#include <array>
#include <cstdint>

namespace pat::sim {
class World;
struct CommandContent;
}  // namespace pat::sim

namespace pat::sim::crisis {

/// Inputs to the coup estimate in hundredths of a point. Strengths and shares are in [0, 10000].
struct CoupInputs {
    std::int32_t guard_control_x100 = 0;
    std::int32_t guard_pull_x100 = 0;
    std::int32_t strength_x100 = 0;
    std::int32_t claim_strength_x100 = 0;
    std::int32_t secrecy_x100 = 0;
    std::int32_t authority_x100 = 0;
    std::int32_t loyal_factions_x100 = 0;
    std::int32_t organizer_suspicion_x100 = 0;
    std::int32_t rival_claim_x100 = 0;
    bool known = false;
    bool throne_vacant = false;
};

struct CoupEstimate {
    std::int32_t coup_power_x100 = 0;
    std::int32_t resist_power_x100 = 0;
    std::int32_t diff_x100 = 0;
    std::array<std::int32_t, kCoupTerms> terms{};  ///< In CoupTerm order.
    std::uint16_t sigmoid_pm = 0;
    std::uint16_t partial_share_pm = 0;
    std::uint16_t p_success = 0;
    std::uint16_t p_partial = 0;
};

struct CoupRoll {
    CoupOutcome outcome = CoupOutcome::Failed;
    std::uint8_t severity = 0;
};

/// Projects the current plot and realm, with no simulation changes. Disabled crisis content has no inputs.
[[nodiscard]] CoupInputs coup_inputs(const World& world, const Plot& plot, const CommandContent& content);

/// The same deterministic calculation serves preview and resolution. Probabilities are per mille.
[[nodiscard]] CoupEstimate estimate_coup(const CoupInputs& inputs, const CrisisRules& rules);

/// Reconstruct the odds from already weighted, recorded terms. Never samples the current world again.
[[nodiscard]] CoupEstimate coup_from_terms(const std::array<std::int32_t, kCoupTerms>& terms,
                                           const CrisisRules& rules);

/// Maps one caller-supplied roll in [0, 999] to the outcome. This function consumes no randomness.
[[nodiscard]] CoupRoll roll_coup(const CoupEstimate& estimate, const CrisisRules& rules, std::uint16_t roll);

}  // namespace pat::sim::crisis
