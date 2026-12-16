#pragma once

#include "pat/sim/ai/rules.hpp"
#include "pat/sim/world.hpp"

#include <string>
#include <vector>

// The AI invariants that need the balance (docs/dev/ai-model.md section 14), next to the structural ones
// World::check_invariants() checks without them (E17-T02): I-3 the attention points do not exceed the cap
// (cap_mult times the largest refill times the multiplier of the difficulty), I-5 a frame is not older than
// frame_max_age_days, I-8 a commitment is not older than commitment.max_days, I-11 the carried quota does
// not exceed its share of the quota. I-9 (no rejected emissions) is a property of the acceptance runs.

namespace pat::sim::ai {

/// Empty when every rule-dependent AI invariant holds; otherwise human-readable violations.
[[nodiscard]] std::vector<std::string>
check_ai_invariants(const World& world, const AiRules& rules, const State* state = nullptr);

}  // namespace pat::sim::ai
