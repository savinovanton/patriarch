#pragma once

#include "pat/sim/ai/view.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>

namespace pat::sim::ai {

/// E15 §7.3. Only an internal answer may use the responder's last recorded priorities.
/// A house without an agent uses the diplomacy model's separate fallback. A missing
/// priority on an existing agent contributes zero, even before its first deliberation.
[[nodiscard]] inline std::optional<std::int32_t>
goal_affinity(const AiView& view, DynastyId responder, diplomacy::OfferKind kind) {
    if (view.viewer() != responder || !view.agent())
        return std::nullopt;
    GoalKind goal;
    switch (kind) {
        case diplomacy::OfferKind::Alliance:
        case diplomacy::OfferKind::Pledge:
            goal = GoalKind::ProtectSelf;
            break;
        case diplomacy::OfferKind::ClaimSupport:
            goal = GoalKind::PreparePlot;
            break;
        case diplomacy::OfferKind::Favor:
            goal = GoalKind::GainFavor;
            break;
        default:
            return 0;
    }
    const auto prior = view.prior_goal(goal);
    return prior ? std::clamp<std::int32_t>(prior->utility / 100, 0, 10) : 0;
}

}  // namespace pat::sim::ai
