#pragma once

#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/tables.hpp"

#include <optional>

namespace pat::sim {
class World;
struct TickContext;

namespace religion {
/// Own head and household facts, public estate shares and public imperial policy only.
struct StanceInputs {
    std::int32_t zeal = 0;
    std::int32_t court_favor_x100 = 5000;
    bool disgraced = false;
    std::int32_t estates_pm = 0;
    std::int32_t emperor_authority_x100 = 5000;
    ChurchPolicy policy = ChurchPolicy::Normal;
};

struct StanceEvaluation {
    std::int32_t utility = 0;
    std::int32_t threshold = 0;
    std::uint16_t reason = 400;
    std::optional<FaithStance> target;
    economy::Breakdown breakdown;
};

/// Authoritative integer utility, thresholds and hysteresis for both AI callers.
[[nodiscard]] StanceEvaluation evaluate_stance(const ReligionRules& rules,
                                               const DynastyFaithRow& row,
                                               Date today,
                                               StanceInputs inputs,
                                               std::int32_t faith_bias_pm = 1000);
[[nodiscard]] bool stance_decision_slot(DynastyId house, Date today, const ReligionRules& rules);
/// Calendar slots run daily; only the selected household is evaluated every six months.
void ai_stance(World& world, TickContext& context, const ReligionRules& rules);
}  // namespace religion
}  // namespace pat::sim
