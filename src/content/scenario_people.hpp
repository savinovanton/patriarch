#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"

namespace pat::content::detail {

inline constexpr int kFirstScenarioYear = 1600;

[[nodiscard]] ScenarioPeopleResult build_population(const ScenarioDefinition& definition, std::uint64_t seed);

void read_scenario_people(const data::ContentRegistry& registry,
                          const data::ContentObject& manifest,
                          std::span<const data::ContentObject* const> houses,
                          std::span<const data::ContentObject* const> branches,
                          ScenarioDefinition& definition,
                          ErrorSink& errors);

}  // namespace pat::content::detail
