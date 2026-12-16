#pragma once

#include "pat/game/save_catalog.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/ui/menu.hpp"

#include <span>

namespace pat::game {

/// Projects scan_saves() in catalogue order. Reads only the supplied summaries, never a save payload.
[[nodiscard]] ui::MenuSnapshot menu_snapshot_from_catalog(std::span<const SaveEntry> catalog,
                                                          const loc::Localizer& loc);

}  // namespace pat::game
