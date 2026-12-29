#pragma once

#include "pat/game/army_view.hpp"

namespace pat::game {

/// Populate order previews only; all eligibility and targets are rechecked on submission.
void fill_army_orders(const ArmyContext&, sim::army::ArmyId, const ArmySelection&, ui::ArmyView&);

}  // namespace pat::game
