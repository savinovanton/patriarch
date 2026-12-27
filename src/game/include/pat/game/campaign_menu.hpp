#pragma once

#include "pat/sim/entity_ids.hpp"

#include <string>

namespace pat::content {
struct ScenarioDefinition;
struct SessionContent;
}  // namespace pat::content

namespace pat::loc {
class Localizer;
}

namespace pat::sim {
class World;
}

namespace pat::ui {
struct MenuCustomHouse;
struct MenuNewGame;
}  // namespace pat::ui

namespace pat::game {

/// The localized options and live house summaries from the campaign's opening world.
[[nodiscard]] ui::MenuNewGame menu_new_game_from_scenario(const content::ScenarioDefinition& definition,
                                                          const sim::World& world,
                                                          const loc::Localizer& loc);

/// A localized scenario house name, or the founded house's stored form. Empty for an unknown house.
[[nodiscard]] std::string campaign_house_name(const content::ScenarioDefinition& definition,
                                              const sim::World& world,
                                              sim::DynastyId dynasty,
                                              const loc::Localizer& loc,
                                              bool genitive = false);

/// The localized full name of a living or archived character, or empty when no name is available.
[[nodiscard]] std::string campaign_person_name(const content::ScenarioDefinition& definition,
                                               const sim::World& world,
                                               sim::CharacterId person,
                                               const loc::Localizer& loc);

/// A localized reason for rejecting the founder form, or an empty string when it is ready.
[[nodiscard]] std::string custom_house_error(const ui::MenuCustomHouse& custom,
                                             const content::SessionContent& session,
                                             const loc::Localizer& loc);

}  // namespace pat::game
