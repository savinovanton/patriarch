#pragma once

#include "pat/sim/family/tables.hpp"
#include "pat/sim/marriage_check.hpp"
#include "pat/sim/work_budget.hpp"

#include <optional>
#include <span>
#include <vector>

namespace pat::sim {
namespace ai {
struct AiRules;
}

struct MatchFilter {
    const FaithPolicy* faith = nullptr;
    /// Envoys already selected during this tick, before their commands reach the next boundary.
    std::span<const family::Negotiation> reserved{};
    /// Optional caller-owned quota. Exhaustion stops the scan in ascending person id order.
    WorkBudget* budget = nullptr;
    const ai::AiRules* ai = nullptr;
};

struct RankedMatch {
    CharacterId person;
    std::int32_t match_value = 0;
    /// An empty prediction is a player's choice. Never substitute an AI decision for that house.
    std::optional<bool> would_accept;
    family::Negotiation terms;
    [[nodiscard]] bool operator==(const RankedMatch&) const = default;
};

/// Shared, read-only E8/E17 ranking of legal, affordable adult matches (value descending, id ascending).
/// Detailed checks stop at the configured per-house candidate cap or caller quota. Callers apply their
/// own value threshold and decide whether to pursue a proposal.
[[nodiscard]] std::vector<RankedMatch> rank_matches(const World& world,
                                                    const MarriageRules& rules,
                                                    CharacterId member,
                                                    const MatchFilter& filter = {});

/// E8 background houses only. Saves capped searches in World and emits envoys for the next boundary.
struct TickContext;
void plan_marriage_envoys(World& world,
                          const MarriageRules& rules,
                          const FaithPolicy* faith,
                          TickContext& tick);

}  // namespace pat::sim
