#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/army/tables.hpp"

#include <cstdint>
#include <memory>

namespace pat::sim {
class World;
namespace army {
struct ArmyRules;
class Routes;
}  // namespace army
}  // namespace pat::sim

namespace pat::content {
struct ScenarioDefinition;
struct ProvinceGraphContent;

namespace detail {

struct CampaignArmy {
    std::shared_ptr<const sim::army::ArmyRules> rules;
    std::shared_ptr<const sim::army::Routes> routes;
    std::uint64_t rules_hash = 0;
};

/// Explicit opt-in for a fresh, pre-tick campaign; never called when loading an existing save.
/// The graph may come from a different registry: its symbolic keys bind it to this world's IDs.
/// Discard the candidate world on error. Ordinary army.commanders appoints existing office holders
/// after the court's opening appointments; this helper does not create characters or offices.
[[nodiscard]] core::Result<CampaignArmy> prepare_campaign_army(sim::World& fresh_world,
                                                               const ScenarioDefinition& definition,
                                                               sim::army::FrontState initial_state,
                                                               const ProvinceGraphContent& graph_content);

}  // namespace detail
}  // namespace pat::content
