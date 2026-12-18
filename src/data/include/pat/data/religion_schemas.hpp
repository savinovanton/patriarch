#pragma once
#include "pat/data/schema.hpp"

#include <array>
#include <string_view>
namespace pat::data {
inline constexpr std::string_view kReligionRulesKind = "religion_balance";
inline constexpr std::string_view kFaithKind = "faith";
inline constexpr std::string_view kReligionSetupKind = "religion_setup";
inline constexpr std::array<std::string_view, 3> kReligionKinds{
    kReligionRulesKind, kFaithKind, kReligionSetupKind};
void add_religion_schemas(SchemaSet& set);
}  // namespace pat::data
