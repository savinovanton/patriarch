#pragma once

#include "pat/game/campaign_views.hpp"
#include "pat/ui/crisis_actions.hpp"

#include <optional>
#include <string>

namespace pat::sim {
struct PortfolioRules;
namespace economy {
class Breakdown;
}
}  // namespace pat::sim

namespace pat::game {

/// Short-lived inputs from a single immutable snapshot. The player is the only actor.
struct CrisisContext {
    const loc::Localizer& loc;
    const sim::World& world;
    sim::DynastyId viewer;
    sim::CommandContent rules;
    const sim::PortfolioRules* portfolios = nullptr;
    CampaignViewNames names{};
    std::string capital{};
};

[[nodiscard]] bool crisis_available(const CrisisContext& context);
[[nodiscard]] bool crisis_player_active(const CrisisContext& context);
[[nodiscard]] std::string crisis_house(const CrisisContext& context, sim::DynastyId id);
[[nodiscard]] ui::CrisisPerson crisis_person(const CrisisContext& context, sim::CharacterId person);
[[nodiscard]] ui::Explanation crisis_explanation(const loc::Localizer& loc,
                                                 const sim::economy::Breakdown& tree);
[[nodiscard]] ui::Explanation crisis_decision_explanation(const loc::Localizer& loc,
                                                          const sim::economy::Breakdown& tree);
[[nodiscard]] ui::CrisisControl crisis_control(const CrisisContext& context, ui::CrisisRequest request);
/// Revalidate against the current snapshot before queueing. Never reprice or redirect an old order.
[[nodiscard]] std::optional<sim::Command> crisis_order(const CrisisContext& context,
                                                       const ui::CrisisRequest& request);

}  // namespace pat::game
