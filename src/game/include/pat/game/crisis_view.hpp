#pragma once

#include "pat/game/crisis_actions.hpp"
#include "pat/ui/crisis_views.hpp"

#include <cstddef>
#include <span>

namespace pat::game {

[[nodiscard]] ui::RealmStateView build_realm_state_view(const CrisisContext& context);
[[nodiscard]] ui::CrisisBulletin build_crisis_bulletin(const CrisisContext& context);
[[nodiscard]] ui::StabilityMapView
build_stability_map_view(const CrisisContext& context,
                         std::size_t map_province_count,
                         std::span<const sim::ProvinceId> map_to_world = {});

}  // namespace pat::game
