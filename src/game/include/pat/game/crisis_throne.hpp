#pragma once

#include "pat/game/crisis_actions.hpp"
#include "pat/ui/crisis_throne.hpp"

namespace pat::game {

[[nodiscard]] ui::ThroneView build_throne_view(const CrisisContext& context);

/// Shared claim-strength tooltip for the character card and the throne ranking.
[[nodiscard]] ui::Explanation claim_explanation(const loc::Localizer& loc,
                                                const sim::World& world,
                                                sim::CharacterId character,
                                                const sim::CommandContent& content);

}  // namespace pat::game
