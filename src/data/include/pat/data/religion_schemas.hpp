#pragma once
#include "pat/data/schema.hpp"

#include <array>
#include <string_view>
namespace pat::data {
inline constexpr std::string_view kReligionRulesKind = "religion_balance";
inline constexpr std::string_view kFaithKind = "faith";
inline constexpr std::array<std::string_view, 2> kReligionKinds{kReligionRulesKind, kFaithKind};
void add_religion_schemas(SchemaSet& set);
}  // namespace pat::data
