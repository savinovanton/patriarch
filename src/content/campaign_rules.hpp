#pragma once

#include "pat/content/campaign.hpp"
#include "pat/content/dynasty_scenario.hpp"
#include "pat/content/scenario_content.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/court/portfolio_rules.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/events/dispatch.hpp"
#include "pat/sim/game/founding.hpp"
#include "pat/sim/relations_rules.hpp"

#include <memory>
#include <string_view>

namespace pat::content {

/// A named campaign is the only mode that binds E30's player and goals to this full roster.
struct CampaignRules {
    sim::game::FoundingRules founding;
    std::shared_ptr<const sim::RelationsRules> relations;
    std::shared_ptr<const sim::crisis::CrisisRules> crisis;
    std::shared_ptr<const sim::PortfolioRules> portfolios;
    std::shared_ptr<const sim::events::EventSet> event_set;
    sim::events::DispatchConfig events;
    std::vector<sim::Command> start_events;
    std::shared_ptr<const data::ContentRegistry> registry;
    std::vector<sim::ProvinceId> court_region;
    bool original_roster = false;
};

namespace detail {

[[nodiscard]] core::Result<SessionContent> campaign_session(const ScenarioDefinition& definition,
                                                            ScenarioPeopleSetup& setup,
                                                            const loc::Localizer& localizer);
[[nodiscard]] std::optional<sim::game::Goal> campaign_goal(const ScenarioDefinition& definition,
                                                           std::string_view key);
void install_campaign_house_systems(sim::Simulation& simulation, const CampaignRules& campaign);
void install_campaign_events(sim::Simulation& simulation, const SessionContent& content);
/// Only fresh campaigns use these defaults. Restoring a saved World never calls this initializer.
void install_campaign_opening(const ScenarioDefinition& definition,
                              ScenarioPeopleSetup& setup,
                              const sim::game::FoundingRules& rules);

}  // namespace detail
}  // namespace pat::content
