#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/core/result.hpp"
#include "pat/sim/succession_rules.hpp"

namespace pat::content {

using SuccessionRulesResult = core::Result<sim::SuccessionRules, std::vector<data::LoadError>>;

/// Read the unique succession_rules "main". The returned rules may outlive the content registry.
[[nodiscard]] SuccessionRulesResult build_succession_rules(const data::ContentRegistry& registry);

}  // namespace pat::content
