#pragma once

#include "pat/game/campaign_views.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/ui/explanation.hpp"

#include <functional>
#include <string>

namespace pat::sim::economy {
class Breakdown;
}

namespace pat::game {

/// Only valid for one immutable snapshot. The viewer controls a house, never the crown.
struct ArmyContext {
    const loc::Localizer& loc;
    const sim::World& world;
    sim::DynastyId viewer;
    sim::CommandContent rules;
    CampaignViewNames names{};
    std::function<std::string(sim::ProvinceId)> province_name{};
};

[[nodiscard]] bool army_available(const ArmyContext&);
[[nodiscard]] bool visible_military_province(const ArmyContext&, sim::ProvinceId);
[[nodiscard]] const sim::army::Army* visible_army(const ArmyContext&, sim::army::ArmyId);
[[nodiscard]] bool army_belongs_to_viewer(const ArmyContext&, const sim::army::Army&);
[[nodiscard]] const sim::army::Army* own_army(const ArmyContext&, sim::army::ArmyId);
[[nodiscard]] bool visible_army_supply(const ArmyContext&, sim::ProvinceId);
[[nodiscard]] bool visible_battle(const ArmyContext&, const sim::army::BattleReport&);
[[nodiscard]] const sim::army::ArmyRules& military_rules(const ArmyContext&);
[[nodiscard]] std::string army_person(const ArmyContext&, sim::CharacterId);
[[nodiscard]] std::string army_province(const ArmyContext&, sim::ProvinceId);
[[nodiscard]] std::string army_owner(const ArmyContext&, sim::army::Owner);
[[nodiscard]] std::string army_denial(const ArmyContext&, const sim::army::Denials&);
[[nodiscard]] ui::Explanation army_explanation(const ArmyContext&, const sim::economy::Breakdown&);

}  // namespace pat::game
