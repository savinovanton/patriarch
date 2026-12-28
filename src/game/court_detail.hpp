#pragma once

#include "pat/game/court_view.hpp"
#include "pat/sim/court/tables.hpp"

namespace pat::game::court_detail {
[[nodiscard]] ui::CourtPerson
person(const CourtContext& ctx, sim::CharacterId id, sim::DynastyId at_decision = {});
[[nodiscard]] ui::CourtScoreView score(const CourtContext& ctx, const sim::court::Contender& contender);
[[nodiscard]] ui::CourtCandidateListView
candidates(const CourtContext& ctx, const sim::OfficeDef& office, const ui::CourtSelection& selection);
}  // namespace pat::game::court_detail
