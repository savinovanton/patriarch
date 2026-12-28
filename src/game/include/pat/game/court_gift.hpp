#pragma once

#include "pat/game/court_context.hpp"
#include "pat/ui/court_dialogs.hpp"

#include <optional>

namespace pat::game {
/// Fresh previews for the four gift-board amounts. Never exposes another house's treasury.
[[nodiscard]] ui::GiftSnapshot court_gift_snapshot(const CourtContext& ctx, std::size_t selected = 0);
/// Revalidates one of the four board amounts against the current world before returning a command.
[[nodiscard]] std::optional<sim::Command> court_gift_order(const CourtContext& ctx, std::int64_t rubles);
}  // namespace pat::game
