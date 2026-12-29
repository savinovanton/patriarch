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

enum class Forecast : std::uint8_t;

/// Optional continuation for an E17 pass. The last visited person is a stable key, even when
/// the row was filtered out. No uncharged candidate can advance it.
struct MatchScan {
    CharacterId cursor;
    std::int32_t remaining = 0;
    bool complete = false;
};

struct MatchFilter {
    const FaithPolicy* faith = nullptr;
    /// Envoys already selected during this tick, before their commands reach the next boundary.
    std::span<const family::Negotiation> reserved{};
    /// Optional caller-owned quota. Exhaustion stops the scan in ascending person id order.
    WorkBudget* budget = nullptr;
    const ai::AiRules* ai = nullptr;
    MatchScan* scan = nullptr;
    bool public_estimate = false;
};

struct RankedMatch {
    CharacterId person;
    std::int32_t match_value = 0;
    /// An empty prediction is a player's choice. Never substitute an AI decision for that house.
    std::optional<bool> would_accept;
    family::Negotiation terms;
    std::optional<Forecast> forecast{};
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
/// A same-tick offer reserves both people before it reaches the negotiation table.
[[nodiscard]] bool reserved_for_envoy(std::span<const family::Negotiation> offers, CharacterId id);

struct TickContext;
struct Command;
/// Include earlier orders in the snapshot used for eligibility, shared capacity and inbox limits.
void reserve_marriage_envoys(const World& world,
                             const MarriageRules& rules,
                             const FaithPolicy* faith,
                             std::span<const Command> commands,
                             std::vector<family::Negotiation>& reserved);
void plan_marriage_envoys(World& world,
                          const MarriageRules& rules,
                          const FaithPolicy* faith,
                          TickContext& tick);

}  // namespace pat::sim
