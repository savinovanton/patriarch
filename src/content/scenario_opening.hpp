#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"

#include <map>
#include <string_view>

namespace pat::content::detail {

/// The manifest has exactly one holding per province. An empty owner denotes the crown.
using OpeningOwners = std::map<std::string_view, std::string_view>;

void read_scenario_opening(const data::ContentRegistry& registry,
                           std::span<const data::ContentObject* const> domains,
                           const OpeningOwners& owners,
                           ScenarioDefinition& definition,
                           ErrorSink& errors);

}  // namespace pat::content::detail
