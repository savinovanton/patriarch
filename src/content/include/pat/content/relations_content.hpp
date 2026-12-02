#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/core/result.hpp"
#include "pat/sim/relations_rules.hpp"

#include <vector>

namespace pat::content {

using RelationsRulesResult = core::Result<sim::RelationsRules, std::vector<data::LoadError>>;

/// Reads relations_rules "main", resolves trait references to stable slots and reports positioned errors.
[[nodiscard]] RelationsRulesResult build_relations_rules(const data::ContentRegistry& registry);

}  // namespace pat::content
