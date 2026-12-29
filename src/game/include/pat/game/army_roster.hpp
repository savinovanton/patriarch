#pragma once

#include "pat/game/army_view.hpp"
#include "pat/ui/army_roster_window.hpp"

namespace pat::game {

[[nodiscard]] std::optional<ui::ArmyRosterView>
build_army_roster(const ArmyContext&, ui::ArmyRosterPage, sim::army::ArmyId selected = 0);

/// An order review is a binding offer for a specific regiment and target.
[[nodiscard]] std::optional<sim::Command> army_assault_order(const ArmyContext&, sim::army::SiegeId);
[[nodiscard]] std::optional<sim::Command>
army_front_order(const ArmyContext&, sim::army::ArmyId, bool recall);

}  // namespace pat::game
