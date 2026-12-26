#pragma once

#include "pat/game/hud_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/hud_snapshot.hpp"
#include "pat/ui/menu.hpp"

#include <string>

namespace pat::game {

[[nodiscard]] std::string succession_house_name(const loc::Localizer& loc, sim::DynastyId dynasty);
[[nodiscard]] std::string succession_holding_name(const loc::Localizer& loc, sim::ProvinceId province);
[[nodiscard]] ui::MenuNewGame succession_menu(const loc::Localizer& loc, const sim::World& world);
[[nodiscard]] ui::HudSnapshot
succession_hud(const loc::Localizer& loc, const sim::World& world, HudOptions options = {});

}  // namespace pat::game
