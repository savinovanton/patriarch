#pragma once

#include "pat/game/army_context.hpp"
#include "pat/ui/army_muster_window.hpp"

#include <optional>

namespace pat::game {
[[nodiscard]] std::optional<ui::ArmyMusterView>
build_army_muster_view(const ArmyContext&, const ui::ArmyMusterRequest&, std::uint64_t revision = 0);

/// Returns only a currently legal command whose exact preview still matches the confirmed terms.
[[nodiscard]] std::optional<sim::Command> army_muster_command(const ArmyContext&,
                                                              const ui::ArmyMusterView& confirmed);
}  // namespace pat::game
