#pragma once
#include "pat/content/load_errors.hpp"
#include "pat/sim/religion/rules.hpp"

#include <span>
namespace pat::content {
struct ReligionContent {
    sim::religion::ReligionRules rules;
    std::uint64_t rules_hash = 0;
};
using ReligionRulesResult = core::Result<sim::religion::ReligionRules, std::vector<data::LoadError>>;
using ReligionContentResult = core::Result<ReligionContent, std::vector<data::LoadError>>;
// Requires an error-free registry (data/balance/religion.pd and data/religion/faiths.pd). Trait hints
// reference existing E7 traits but never mutate them; faith references are resolved by the registry.
[[nodiscard]] ReligionRulesResult build_religion_rules(const data::ContentRegistry& registry);
[[nodiscard]] ReligionContentResult load_religion_content(std::span<const data::ContentSource* const> roots);
[[nodiscard]] ReligionContentResult load_religion_content(const data::ContentSource& root);
}  // namespace pat::content
