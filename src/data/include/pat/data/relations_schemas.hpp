#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

namespace pat::data {

inline constexpr std::string_view kRelationsRulesKind = "relations_rules";

void add_relations_schemas(SchemaSet& set);

}  // namespace pat::data
