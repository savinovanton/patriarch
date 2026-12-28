#pragma once

#include "pat/game/court_context.hpp"
#include "pat/sim/command.hpp"
#include "pat/ui/servants_view.hpp"

#include <optional>

namespace pat::game {
[[nodiscard]] ui::ServantsView build_servants_view(const CourtContext& ctx);
[[nodiscard]] ui::HireView
build_hire_view(const CourtContext& ctx, std::uint8_t role, std::uint8_t selected = 0);
[[nodiscard]] ui::FireView build_fire_view(const CourtContext& ctx, std::uint32_t servant);
[[nodiscard]] std::optional<sim::Command> servant_hire_order(const CourtContext& ctx,
                                                             const ui::HireView& reviewed);
[[nodiscard]] std::optional<sim::Command> servant_fire_order(const CourtContext& ctx,
                                                             const ui::FireView& reviewed);
}  // namespace pat::game
