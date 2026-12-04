#pragma once

#include "pat/data/names_schemas.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace pat::loc {

enum class NameCase : std::uint8_t { Nom, Gen, Dat, Acc, Ins, Prep };
enum class NamePart : std::uint8_t { Name, Full, First, Patronymic, Surname };
enum class GrammaticalSex : std::uint8_t { Male, Female, Unknown };

[[nodiscard]] constexpr std::string_view name_case_key(NameCase form) noexcept {
    return form == NameCase::Nom ? "nom" : data::kObliqueNameCases[static_cast<std::size_t>(form) - 1];
}

/// The localized keys of the entity or the parts of a person's name. Fallback is display text
/// for old saves and callers without content data; it is never used to infer oblique forms.
struct Entity {
    std::string_view name;
    std::string_view first;
    std::string_view patronymic;
    std::string_view surname;
    std::string_view fallback;
    GrammaticalSex sex = GrammaticalSex::Unknown;
};

/// A read-only provider for the language of the message being formatted.
class NameForms {
public:
    virtual ~NameForms() = default;
    [[nodiscard]] virtual std::optional<std::string_view> find(std::string_view key,
                                                               NameCase form) const noexcept = 0;
};

}  // namespace pat::loc
