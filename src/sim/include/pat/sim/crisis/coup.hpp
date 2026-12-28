#pragma once

#include "pat/sim/crisis/coup_math.hpp"
#include "pat/sim/crisis_rules.hpp"

#include <memory>

namespace pat::sim {
class System;
namespace economy {
class Breakdown;
}
}  // namespace pat::sim

namespace pat::sim::crisis {

/// Signed contribution of each side. The same layout is used for forecasts and saved results.
void explain_coup_power(const CoupEstimate& odds, economy::Breakdown& difference);

/// Both estimates use the same nine weighted terms and never consume randomness.
/// Callers exposing a plot outside the simulation must first check the viewer's access.
[[nodiscard]] CoupEstimate preview_coup(const World& world,
                                        const Plot& plot,
                                        const CommandContent& content,
                                        economy::Breakdown* difference = nullptr,
                                        economy::Breakdown* chance = nullptr);

[[nodiscard]] std::unique_ptr<System> make_coup_system(std::shared_ptr<const CrisisRules> rules);

}  // namespace pat::sim::crisis
