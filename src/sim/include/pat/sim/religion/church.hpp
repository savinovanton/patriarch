#pragma once

#include "pat/sim/religion/tables.hpp"

namespace pat::sim {
class World;
struct TickContext;

namespace economy {
class Breakdown;
}

namespace religion {

struct ChurchMonthlyInputs {
    std::int32_t emperor_authority_x100 = 5000;  ///< Missing E12 uses 50 points.
    std::uint8_t crisis_phase = 0;
    std::uint16_t ob_avg_pm = 0;  ///< The share cached at the previous monthly step.
    std::int32_t schism_houses = 0;
};

struct ChurchMonthlyPlan {
    std::int32_t authority_x100;
    std::int32_t unity_x100;
    std::int32_t dependence_x100;
    std::int32_t veto_heat_x100;
    ChurchAgenda agenda;
    ChurchPolicy policy;
};

// The planner checks these at the next boundary. Command validation uses the actual application date.
[[nodiscard]] bool agenda_unlocked(const ChurchState& church, const ReligionRules& rules, Date apply_on);
[[nodiscard]] bool policy_unlocked(const ChurchState& church,
                                   const ReligionRules& rules,
                                   std::uint8_t crisis_phase,
                                   Date apply_on);

/// One monthly step from the current snapshot, with optional explanations of the targets,
/// agenda utilities and policy target. The dates are checked at the next command boundary.
[[nodiscard]] ChurchMonthlyPlan plan_church_monthly(const ChurchState& church,
                                                    const ReligionRules& rules,
                                                    ChurchMonthlyInputs inputs,
                                                    Date apply_on,
                                                    economy::Breakdown* targets = nullptr,
                                                    economy::Breakdown* agenda = nullptr,
                                                    economy::Breakdown* policy = nullptr);

/// Share of persecuted faiths in one province using the rules-derived status table.
[[nodiscard]] std::uint16_t persecuted_share_pm(const ProvinceFaithRow& row,
                                                const std::array<std::uint8_t, kMaxFaiths + 1>& status);

/// Population-weighted share of persecuted faiths, or equal province weights in a world without E9.
[[nodiscard]] std::uint16_t persecuted_share_pm(const World& world, const ReligionRules& rules);

/// Section 5.4. The realm input in hundredths of a point and its optional explanation (21900).
[[nodiscard]] std::int32_t church_conflict_x100(const ChurchState& church,
                                                const ReligionRules& rules,
                                                std::uint16_t ob_avg_pm,
                                                economy::Breakdown* explain = nullptr);

/// Queues the Church's monthly decisions for the next command boundary.
void church_monthly(const World& world, TickContext& context, const ReligionRules& rules);

}  // namespace religion
}  // namespace pat::sim
