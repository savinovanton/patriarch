#pragma once

#include "pat/game/army_context.hpp"
#include "pat/ui/army_map_view.hpp"

#include <cstddef>
#include <span>

namespace pat::game {

/// Same map binding as owner_palette: index zero unused; an empty binding maps i to world i-1.
/// Exact visible stacks and province layers; routes and destinations belong only to the viewer.
[[nodiscard]] ui::MapMarkersView build_map_markers_view(const ArmyContext&,
                                                        std::size_t map_province_count,
                                                        std::span<const sim::ProvinceId> map_to_world = {});

}  // namespace pat::game
