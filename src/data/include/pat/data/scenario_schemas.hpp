#pragma once

#include "pat/data/schema.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace pat::data {

inline constexpr std::string_view kScenarioKind = "scenario";
inline constexpr std::string_view kScenarioHouseKind = "house";
inline constexpr std::string_view kScenarioBranchKind = "scenario_branch";
inline constexpr std::string_view kScenarioGoalPresetKind = "goal";
inline constexpr std::string_view kScenarioCrisisKind = "scenario_crisis";
inline constexpr std::string_view kScenarioRevenueKind = "scenario_revenue";
inline constexpr std::string_view kScenarioWarKind = "scenario_war";
inline constexpr std::string_view kOfficeAssignKind = "office_assign";
inline constexpr std::string_view kOfficeSeatKind = "office_seat";
inline constexpr std::string_view kScenarioDirectory = "scenarios/";
inline constexpr std::string_view kLegacyDemoScenario = "m1_demo";
inline constexpr std::string_view kScenarioManifest = "scenario.pd";

/// Saved stability component order, followed by legacy.
inline constexpr std::array<std::string_view, 9> kOpeningCrisisComponentKeys{
    "fiscal", "war", "recruit", "mood", "court", "church", "clarity", "authority", "legacy"};
inline constexpr std::array<std::string_view, 3> kOpeningCrisisProjectKeys{"war", "taxes", "purges"};

// These four paths are also explicit imports of m1_demo. The other three domains
// remain available to their standalone loaders, never to an unrelated scenario.
inline constexpr std::array<std::string_view, 4> kLegacyDemoDomains{
    "scenarios/m1/holdings.pd",
    "scenarios/m1/economy_start.pd",
    "scenarios/m1/trade_nodes.pd",
    "scenarios/m1/ai_agents.pd",
};

[[nodiscard]] inline bool is_shared_m1_domain(std::string_view path) noexcept {
    return std::ranges::find(kLegacyDemoDomains, path) != kLegacyDemoDomains.end() ||
           path == "scenarios/m1/graph.pd" || path == "scenarios/m1/faiths.pd" ||
           path == "scenarios/m1/military.pd";
}

/// Directory id of a file under scenarios/<id>/, or empty for other paths.
[[nodiscard]] inline std::string_view scenario_id_from_path(std::string_view path) noexcept {
    if (!path.starts_with(kScenarioDirectory)) {
        return {};
    }
    path.remove_prefix(kScenarioDirectory.size());
    const auto slash = path.find('/');
    return slash == std::string_view::npos ? std::string_view{} : path.substr(0, slash);
}

/// Directory id when the path is the manifest at scenarios/<id>/scenario.pd.
[[nodiscard]] inline std::string_view scenario_id_from_manifest(std::string_view path) noexcept {
    const auto id = scenario_id_from_path(path);
    return !id.empty() && path.substr(kScenarioDirectory.size() + id.size() + 1) == kScenarioManifest
               ? id
               : std::string_view{};
}

/// Scenario envelopes are opt-in; people generation and world assembly are separate consumers.
void add_scenario_schemas(SchemaSet& schemas);

}  // namespace pat::data
