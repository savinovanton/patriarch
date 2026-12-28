#pragma once

#include "pat/game/court_context.hpp"
#include "pat/ui/court_view.hpp"

#include <cstdint>
#include <optional>

namespace pat::game {

[[nodiscard]] ui::CourtView build_court_view(const CourtContext& ctx,
                                             const ui::CourtSelection& selection = {});
[[nodiscard]] std::optional<ui::OfficeView> build_office_view(const CourtContext& ctx,
                                                              const ui::CourtSelection& selection);
/// A stale seat, foreign household or disallowed payment cannot silently become a different order.
[[nodiscard]] std::optional<sim::Command> court_petition_order(const CourtContext& ctx,
                                                               const ui::CourtSelection& selection);
[[nodiscard]] std::optional<sim::Command> court_withdrawal_order(const CourtContext& ctx,
                                                                 std::uint32_t petition);
}  // namespace pat::game
