#pragma once

#include "pat/data/schema.hpp"

#include <array>
#include <string_view>

// Schemas of the name and portrait pools (E7-T09, docs/gdd/01-dynasty.md section 2.1,
// docs/dev/names.md, docs/dev/data-reference.md). They describe data/names/*.pd and are registered by
// content_schemas(). The module depends on core only: turning the loaded objects into pat::sim::NamePools
// is the job of the pat::content module (src/content), which sees both.
//
// The value corridors written here mirror pat::sim::validate(const NamePools&) (names.cpp) so that most
// mistakes are reported with file:line:column by the schema (PD104); validate() stays the final check of
// the assembled pools (rules that span objects: patronymic forms for men only, unique portrait ids,
// a portrait for every sex and life stage).

namespace pat::data {

/// A name of the pool. Many objects.
inline constexpr std::string_view kGivenNameKind = "given_name";
/// The written forms of a house's surname. At most one per dynasty.
inline constexpr std::string_view kSurnameKind = "surname";
/// One portrait id of the pool. Many objects.
inline constexpr std::string_view kPortraitKind = "portrait";
/// How strongly families repeat the names of their elders. Exactly one object; a mod replaces it
/// whole by repeating the same id.
inline constexpr std::string_view kNamingRulesKind = "naming_rules";

inline constexpr std::string_view kNameFormKind = "name_form";
inline constexpr std::array<std::string_view, 5> kObliqueNameCases{"gen", "dat", "acc", "ins", "prep"};

/// Localization reads these files directly, outside the simulation registry.
[[nodiscard]] constexpr bool is_name_forms_file(std::string_view path) noexcept {
    return path.starts_with("names/forms_") && path.ends_with(".pd");
}

[[nodiscard]] ObjectSchema name_form_schema();

/// Registers the name and portrait definitions and the localization-only name form schema.
void add_names_schemas(SchemaSet& set);

}  // namespace pat::data
