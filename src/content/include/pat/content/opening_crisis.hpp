#pragma once

#include "pat/core/result.hpp"
#include "pat/sim/crisis/tables.hpp"

#include <optional>
#include <vector>

namespace pat::content {

struct ScenarioDefinition;
struct ScenarioPeopleSetup;

struct OpeningCrisis {
    sim::crisis::Realm realm;
    std::vector<sim::crisis::StanceRow> stances;
    std::vector<sim::crisis::Suspicion> suspicions;
};

/// Resolves the optional authored crisis state without changing the scenario world.
[[nodiscard]] core::Result<std::optional<OpeningCrisis>>
read_opening_crisis(const ScenarioDefinition& definition,
                    const ScenarioPeopleSetup& setup,
                    const sim::crisis::CrisisRules& rules);

}  // namespace pat::content
