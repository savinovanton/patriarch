#pragma once

#include "pat/data/schema.hpp"

#include <array>
#include <string_view>

namespace pat::data {

inline constexpr std::string_view kSuccessionRulesKind = "succession_rules";

// In stable SuccessionLaw order. The scenario reader also accepts the legacy name "primogeniture".
inline constexpr std::array<std::string_view, 5> kSuccessionLaws{
    "majorat", "minorat", "partition", "family_council", "appointment"};

void add_succession_schemas(SchemaSet& set);

}  // namespace pat::data
