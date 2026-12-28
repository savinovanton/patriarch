#pragma once

#include "pat/game/court_context.hpp"
#include "pat/ui/court_favor_view.hpp"

#include <cstdint>

namespace pat::game {
[[nodiscard]] ui::FavorView build_favor_view(const CourtContext& ctx, std::int64_t gift_kop = 0);
}  // namespace pat::game
