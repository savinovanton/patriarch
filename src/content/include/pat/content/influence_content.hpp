#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/core/result.hpp"
#include "pat/sim/influence_rules.hpp"

namespace pat::content {

using InfluenceRulesResult = core::Result<sim::InfluenceRules, std::vector<data::LoadError>>;

/// Reads influence_rules "main" and resolves its office weights by the court's stable office slots.
[[nodiscard]] InfluenceRulesResult build_influence_rules(const data::ContentRegistry& registry);

}  // namespace pat::content
