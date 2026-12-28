#pragma once

#include "pat/game/campaign_menu.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/game/tables.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace pat::sim {
struct NamePools;
}

namespace pat::game {

namespace detail {

/// Shared menu/house art mapping. An unknown id or unsupported life stage has no painted face.
/// The result is a filename relative to the UI art directory, never an Rml expression or raw path.
[[nodiscard]] std::string_view portrait_file(const sim::NamePools& names, std::uint16_t id);

/// The catalogue provides both forms. Only fallback and user surnames need this rule.
/// For player text the supplied family genitive must agree with the inferred stem.
inline std::string feminine_surname(std::string_view surname, std::string_view genitive = {}) {
    const auto matches = [genitive](std::string_view stem, std::string_view ending) {
        return genitive.empty() || (genitive.size() == stem.size() + ending.size() &&
                                    genitive.starts_with(stem) && genitive.ends_with(ending));
    };
    if (surname.ends_with("ов") || surname.ends_with("ев") || surname.ends_with("ёв") ||
        surname.ends_with("ин") || surname.ends_with("ын")) {
        if (matches(surname, "ых"))
            return std::string(surname) + "а";
    } else if (surname.ends_with("ский") || surname.ends_with("цкий") || surname.ends_with("ой")) {
        const auto stem = surname.substr(0, surname.size() - std::string_view("ий").size());
        if (matches(stem, stem.ends_with("к") ? "их" : "ых"))
            return std::string(stem) + "ая";
    }
    return std::string(surname);
}

inline std::string founded_surname(const sim::game::CustomTexts& house, bool female) {
    return female ? feminine_surname(house.surname, house.house_genitive) : house.surname;
}

}  // namespace detail

/// Uses the live scenario name when available, then the ordinary character display fallback.
[[nodiscard]] inline std::string character_display_name(const loc::Localizer& loc,
                                                        const sim::World& world,
                                                        sim::CharacterId character,
                                                        const core::StringInterner* names,
                                                        const content::ScenarioDefinition* campaign) {
    if (campaign != nullptr) {
        auto name = campaign_person_name(*campaign, world, character, loc);
        if (!name.empty()) {
            return name;
        }
    }
    return character_display_name(world, character, names);
}

}  // namespace pat::game
