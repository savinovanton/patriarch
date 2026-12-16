#pragma once

namespace pat::sim {

class Simulation;
struct InfluenceRules;
struct MarriageRules;

/// Registers the monthly influence income system. Call after the court ledger and before events.
/// The system copies the rules and applies income through commands at the next tick boundary.
void install_influence_systems(Simulation& simulation,
                               const InfluenceRules& rules,
                               const MarriageRules& marriage_rules);

}  // namespace pat::sim
