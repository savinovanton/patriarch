#pragma once

#include "pat/data/schema.hpp"

#include <string_view>

namespace pat::data {

inline constexpr std::string_view kGameRulesKind = "game_rules";

void add_game_score_schemas(SchemaSet& set);

}  // namespace pat::data
