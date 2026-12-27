#pragma once

#include "pat/sim/crisis/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <cstdint>

namespace pat::sim {

class World;
struct CourtRules;
namespace cmd {
struct SetStance;
}

namespace crisis {

struct CrisisBalance;
struct CrisisRules;

[[nodiscard]] constexpr bool coup_window_open(const Realm& realm) noexcept {
    return realm.enabled && (!realm.emperor.valid() || realm.phase == kCoupWindowPhase);
}

/// Kopecks for a valid pledge. Contributions in kind never debit the treasury.
[[nodiscard]] std::int64_t
contribution_cost(Contribution kind, std::int16_t points, const CrisisBalance& rules);

[[nodiscard]] std::int32_t plot_strength(const World& world, PlotId plot);

/// Additional points a house can contribute with its current resources and commitments.
[[nodiscard]] std::int32_t plot_capacity(const World& world,
                                         DynastyId house,
                                         Contribution kind,
                                         const CrisisRules& rules,
                                         const CourtRules& court_rules);

[[nodiscard]] std::int32_t invite_score_x100(const World& world,
                                             const Plot& plot,
                                             DynastyId house,
                                             const CrisisRules& rules,
                                             const CourtRules& court_rules,
                                             economy::Breakdown* explanation = nullptr);

/// Uses the stance update that will be applied before the AI order on the next tick.
[[nodiscard]] std::int32_t invite_score_x100(const World& world,
                                             const Plot& plot,
                                             const cmd::SetStance& projected,
                                             const CrisisRules& rules,
                                             const CourtRules& court_rules,
                                             economy::Breakdown* explanation = nullptr);

struct PlotWeek {
    std::int32_t readiness_x100 = 0;
    std::int32_t secrecy_x100 = 0;
    std::int32_t exposure_x100 = 0;
    std::int32_t detect_pm = 0;
    bool idle = false;
};

/// Exposure is the projection for a plot that survives the disclosure check.
[[nodiscard]] PlotWeek calculate_plot_week(const World& world,
                                           const Plot& plot,
                                           const CrisisRules& rules,
                                           economy::Breakdown* explanation = nullptr);

}  // namespace crisis
}  // namespace pat::sim
