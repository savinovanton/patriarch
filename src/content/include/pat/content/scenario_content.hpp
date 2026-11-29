#pragma once

#include "pat/core/result.hpp"
#include "pat/data/content_loader.hpp"
#include "pat/data/content_registry.hpp"
#include "pat/data/content_source.hpp"
#include "pat/sim/date.hpp"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pat::content {

struct ScenarioHouse {
    std::string key;
    std::string dynasty;
    std::string file;
    data::SourcePos pos;
    data::TypedBlock fields;  // Positioned input for the T05 people and T06 domain builders.
};

struct ScenarioGoalPreset {
    std::string key;
    std::string type;
    std::string name_key;
    std::string desc_key;
};

struct ScenarioDomainObject {
    std::string file;
    data::TypedObject object;
};

struct ScenarioDefinition {
    std::string key;
    std::string file;
    std::string name_key;
    std::string desc_key;
    sim::Date start_date;
    std::string crown;
    std::string emperor;
    bool custom_house = false;
    // Only the pre-E30, character-free m1_demo adapter may use this profile. T07/T08 replace it.
    bool legacy_demo = false;
    std::vector<std::string> playable;
    std::vector<std::string> scored;
    std::vector<std::string> foundable_provinces;
    std::string default_goal;
    std::vector<ScenarioGoalPreset> goal_presets;
    std::vector<std::string> includes;                 // Root-relative, in manifest order.
    std::vector<ScenarioHouse> houses;                 // Include order, then file order.
    std::vector<ScenarioDomainObject> domain_objects;  // Included domain objects, in manifest order.
    std::vector<std::pair<std::string, std::int64_t>> flags;
    std::vector<std::string> start_events;
};

using ScenarioResult = core::Result<ScenarioDefinition, std::vector<data::LoadError>>;

/// Loads the manifest and its included files with the shared content definitions. No World is built.
[[nodiscard]] ScenarioResult load_scenario(const data::ContentSource& source, std::string_view id);
[[nodiscard]] ScenarioResult load_scenario(const std::filesystem::path& root, std::string_view id);

/// Applies scenario loading to every manifest in the ordered roots for contentlint.
[[nodiscard]] std::vector<data::LoadError> lint_scenarios(std::span<const data::ContentSource* const> roots,
                                                          bool run_rules);

}  // namespace pat::content
