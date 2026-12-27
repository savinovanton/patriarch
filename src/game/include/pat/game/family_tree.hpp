#pragma once

#include "pat/game/world_view.hpp"
#include "pat/ui/family_tree_snapshot.hpp"

namespace pat::game {

/// A read-only view of the focused house and its recorded relatives, including the archive.
/// Unknown focus falls back to the player's head, then the first available family.
/// Pass the campaign definition to display its authored names.
[[nodiscard]] ui::FamilyTreeSnapshot
family_tree_snapshot(const loc::Localizer& loc,
                     const sim::World& world,
                     sim::CharacterId focus = {},
                     const sim::MarriageRules* marriage = nullptr,
                     const sim::SuccessionRules* succession_rules = nullptr,
                     const content::ScenarioDefinition* campaign = nullptr);

}  // namespace pat::game
