#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/sim/religion/rules.hpp"

#include <memory>
#include <vector>

namespace pat::sim {
class Simulation;
namespace army {
class ProvinceGraph;
}

/// Register once after economy, crisis and relations, before event dispatch and AI.
/// The scenario enables religion on World separately. Unbound graph nodes have invalid province ids.
void install_religion_systems(Simulation& simulation,
                              std::shared_ptr<const religion::ReligionRules> rules = {},
                              std::shared_ptr<const army::ProvinceGraph> graph = {},
                              std::vector<ProvinceId> graph_provinces = {});

}  // namespace pat::sim
