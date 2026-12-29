#pragma once

#include "pat/game/army_context.hpp"
#include "pat/game/army_map_view.hpp"
#include "pat/game/army_reports.hpp"
#include "pat/ui/army_views.hpp"

#include <cstdint>
#include <optional>
#include <span>

namespace pat::game {

/// Optional targets originate in the map selection. Order previews never guess the player's destination.
struct ArmySelection {
    std::span<const sim::ProvinceId> destinations{};
    std::span<const std::uint32_t> detach_infantry{};
    std::uint64_t revision = 0;
};

[[nodiscard]] ui::ArmyListView build_army_list_view(const ArmyContext&);
[[nodiscard]] std::optional<ui::ArmyView>
build_army_view(const ArmyContext&, sim::army::ArmyId, const ArmySelection& selection = {});
[[nodiscard]] std::optional<ui::CommanderView> build_commander_view(const ArmyContext&, sim::army::ArmyId);
[[nodiscard]] std::optional<ui::SiegeView> build_siege_view(const ArmyContext&, sim::army::SiegeId);
[[nodiscard]] std::optional<ui::ArmyMoveView>
build_army_move_view(const ArmyContext&, sim::army::ArmyId, sim::ProvinceId);
[[nodiscard]] std::optional<ui::ArmySupplyView>
build_army_supply_view(const ArmyContext&, sim::army::ArmyId, sim::ProvinceId);

/// Revalidate the exact selection at submission time. No fallback to a different unit or amount.
[[nodiscard]] std::optional<sim::Command>
army_order(const ArmyContext&, sim::army::ArmyId, const ArmySelection&, const ui::ArmyOrderRequest&);

}  // namespace pat::game
