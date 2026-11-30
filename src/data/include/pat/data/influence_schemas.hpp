#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

namespace pat::data {

inline constexpr std::string_view kInfluenceRulesKind = "influence_rules";

void add_influence_schemas(SchemaSet& set);

}  // namespace pat::data
