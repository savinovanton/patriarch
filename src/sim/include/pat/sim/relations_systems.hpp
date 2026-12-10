#pragma once

#include "pat/sim/relations_rules.hpp"

#include <memory>

namespace pat::sim {

class Simulation;
struct SuccessionRules;

/// Enables command causes and installs daily feud assessment and monthly unity pressure. Call after family
/// and court systems, before economy and events. Null rules use the default relations balance and the
/// simulation's succession content (or its defaults), respectively.
void install_relations_systems(Simulation& simulation,
                               std::shared_ptr<const RelationsRules> rules = {},
                               std::shared_ptr<const SuccessionRules> succession = {});

}  // namespace pat::sim
