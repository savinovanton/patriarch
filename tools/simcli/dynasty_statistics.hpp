#pragma once

#include "pat/sim/demography.hpp"

#include <iosfwd>

namespace pat::sim {
class Simulation;
}

namespace pat::tools {

/// Advances a dynasty-mode simulation by exactly days ordinary ticks and reports read-only
/// demographic samples. Lifetime measures describe observed cohorts, not uncensored expectations.
void report_dynasty_statistics(sim::Simulation& simulation,
                               int days,
                               std::ostream& output,
                               const sim::DemographyRules& demography = sim::kDefaultDemography);

}  // namespace pat::tools
