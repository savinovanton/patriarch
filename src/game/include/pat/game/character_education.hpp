#pragma once

#include "pat/sim/command.hpp"
#include "pat/ui/character_snapshot.hpp"

namespace pat::game {

[[nodiscard]] ui::CharacterEducation
character_education(const loc::Localizer& loc, const sim::World& world, sim::CharacterId child);

/// An education choice for the current player. An empty tutor clears the assignment.
[[nodiscard]] std::optional<sim::Command>
education_command(const sim::World& world, sim::CharacterId child, std::uint8_t focus, ui::FamilyId tutor);

}  // namespace pat::game
