#pragma once

#include "pat/game/campaign_views.hpp"
#include "pat/game/character_portraits.hpp"
#include "pat/sim/court/eligibility.hpp"
#include "pat/ui/court_denial.hpp"
#include "pat/ui/explanation.hpp"

#include <optional>
#include <string>
#include <vector>

namespace pat::sim::economy {
class Breakdown;
}

namespace pat::game {

/// Short-lived inputs from a single immutable world snapshot. Only the player's own house is private.
struct CourtContext {
    const loc::Localizer& loc;
    const sim::World& world;
    sim::DynastyId viewer;
    sim::CommandContent rules;
    CampaignViewNames names{};
    mutable std::optional<CharacterPortraitIndex> portraits{};

    [[nodiscard]] const CharacterPortraitIndex& portrait_index() const {
        if (!portraits)
            portraits.emplace(world, names.campaign);
        return *portraits;
    }
};

[[nodiscard]] bool court_available(const CourtContext& ctx);
[[nodiscard]] ui::Explanation court_explanation(const loc::Localizer& loc,
                                                const sim::economy::Breakdown& tree);
[[nodiscard]] ui::Explanation court_decision_explanation(const loc::Localizer& loc,
                                                         const sim::economy::Breakdown& tree);
[[nodiscard]] std::vector<ui::CourtDenialView> court_denials(const CourtContext& ctx,
                                                             const sim::OfficeDenials& source);
[[nodiscard]] std::string court_refusal(const loc::Localizer& loc, const sim::CommandError& error);

}  // namespace pat::game
