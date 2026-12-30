#pragma once

#include "pat/data/ai_schemas.hpp"
#include "pat/data/event_schemas.hpp"
#include "pat/data/scenario_schemas.hpp"

#include <string_view>
#include <vector>

namespace pat::content::detail {

// The event set has its own identity. E17 rules are dormant in ordinary M1
// sessions and will be checked separately when a save opts in to agents.
inline std::vector<std::string_view> campaign_exclusions() {
    std::vector<std::string_view> excluded(data::kEventKinds.begin(), data::kEventKinds.end());
    excluded.insert(excluded.end(), data::kAiKinds.begin(), data::kAiKinds.end());
    // Build the historical profiles first. Only the opted-in session binds the graph and war.
    excluded.push_back(data::kScenarioWarKind);
    return excluded;
}

}  // namespace pat::content::detail
