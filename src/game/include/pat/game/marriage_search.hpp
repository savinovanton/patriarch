#pragma once

#include "pat/game/marriage_view.hpp"
#include "pat/ui/marriage_search.hpp"

namespace pat::game {

/// The current one-person unmarried M1 founded house, including restored games.
/// Historical saves without an identified founder do not guess from the current head.
[[nodiscard]] sim::CharacterId solitary_founder(const sim::World& world);

[[nodiscard]] bool
can_search_marriage(const sim::World& world, const sim::MarriageRules& rules, sim::CharacterId person);

/// Query only for an eligible member of the active player's household.
/// An invalid returned member closes an obsolete search after a change of state.
[[nodiscard]] ui::CandidateListView
marriage_search(const loc::Localizer& loc,
                const sim::World& world,
                const sim::MarriageRules& rules,
                ui::FamilyId member,
                const ui::MarriageFilters& filters,
                const sim::FaithPolicy* faith = nullptr,
                const sim::CandidateDisplayNames* display_names = nullptr);

}  // namespace pat::game
