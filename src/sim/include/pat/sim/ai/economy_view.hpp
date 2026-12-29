#pragma once

#include "pat/sim/ai/utility.hpp"
#include "pat/sim/command.hpp"

namespace pat::sim::ai {
/// A quote for this snapshot. Only the typed key and tag can outlive a scheduler pass.
struct EstateChoice {
    GoalKind goal;
    CommandPayload order;
    Candidate assessment;
    /// Months of outlay and construction. A policy without an initial outlay takes effect next month.
    std::int32_t months = 0;
    economy::Kopecks monthly_gain = 0;
    economy::Kopecks payment = 0;
    economy::Kopecks reserve = 0;
    /// Forecast unrest or the uncovered fraction of a current recruitment quota.
    std::int32_t pressure_pm = 0;
};
[[nodiscard]] EstateChoice estimate_estate(const AiRules& rules,
                                           GoalKind goal,
                                           CommandPayload command,
                                           std::uint64_t key,
                                           std::int32_t months,
                                           economy::Kopecks gain = 0,
                                           economy::Kopecks payment = 0,
                                           economy::Kopecks reserve = 0);
}  // namespace pat::sim::ai
