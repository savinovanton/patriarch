#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/content/scenario_content.hpp"

#include <map>
#include <memory>
#include <string_view>

namespace pat::sim::economy {
struct EconomyRules;
}

namespace pat::content::detail {

/// The manifest has exactly one holding per province. An empty owner denotes the crown.
using OpeningOwners = std::map<std::string_view, std::string_view>;

// The lint executable builds the same roster and command log without installing a live court
// or economy. Game and simcli pass the complete world builder. Null disables semantic checks.
using ScenarioPreflight = ScenarioPeopleResult (*)(const ScenarioDefinition&, std::uint64_t);
[[nodiscard]] ScenarioResult
read_scenario(const data::ContentSource& source, std::string_view id, ScenarioPreflight preflight);
void check_opening_links(const ScenarioDefinition& definition,
                         const ScenarioPeopleSetup& roster,
                         ErrorSink& errors);

/// Unmodified group rates when the selected manifest supplies its own ownership share.
[[nodiscard]] std::shared_ptr<const sim::economy::EconomyRules>
previous_campaign_economy(const ScenarioDefinition& definition);

void read_scenario_opening(const data::ContentRegistry& registry,
                           std::span<const data::ContentObject* const> domains,
                           const OpeningOwners& owners,
                           ScenarioDefinition& definition,
                           ErrorSink& errors);

}  // namespace pat::content::detail
