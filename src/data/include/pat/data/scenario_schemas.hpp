#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

namespace pat::data {

inline constexpr std::string_view kScenarioKind = "scenario";
inline constexpr std::string_view kScenarioHouseKind = "house";
inline constexpr std::string_view kScenarioGoalPresetKind = "goal";
inline constexpr std::string_view kOfficeAssignKind = "office_assign";
inline constexpr std::string_view kOfficeSeatKind = "office_seat";
inline constexpr std::string_view kScenarioDirectory = "scenarios/";
inline constexpr std::string_view kLegacyDemoScenario = "m1_demo";
inline constexpr std::string_view kScenarioManifest = "scenario.pd";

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
