#pragma once

#include "pat/game/court_context.hpp"
#include "pat/ui/servants_view.hpp"

namespace pat::game {
[[nodiscard]] ui::ServantsView build_servants_view(const CourtContext& ctx);
[[nodiscard]] ui::HireView
build_hire_view(const CourtContext& ctx, std::uint8_t role, std::uint8_t selected = 0);
[[nodiscard]] ui::FireView build_fire_view(const CourtContext& ctx, std::uint32_t servant);
}  // namespace pat::game
