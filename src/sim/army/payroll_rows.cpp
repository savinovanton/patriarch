#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <utility>
#include <variant>

#include "assault_internal.hpp"
#include "attrition_internal.hpp"
#include "battle_internal.hpp"
#include "movement.hpp"
#include "upkeep_internal.hpp"

namespace pat::sim::army {

std::vector<Army> attrition::project_units(const World& world,
                                           const ArmyRules& rules,
                                           const Routes* routes,
                                           std::span<const Command> orders) {
    auto units = world.army().armies;
    const auto find = [&](ArmyId id) -> Army* {
        const auto it = std::ranges::lower_bound(units, id, {}, &Army::id);
        return it == units.end() || it->id != id ? nullptr : &*it;
    };
    for (const auto& unit : battle::changes(world, rules, orders)) {
        if (auto* at = find(unit.id))
            *at = unit;
    }
    // Marching armies do not fight until the next boundary. Units already at the destination
    // may have lost men in more than one battle and had their supply changed afterwards.
    const BattleReport* assault_report = nullptr;
    for (const auto& command : orders) {
        if (const auto* battle = std::get_if<cmd::ResolveBattle>(&command.payload)) {
            assault_report = battle->report && battle->report->kind == BattleKind::Assault
                                 ? battle->report.get()
                                 : nullptr;
        } else if (const auto* assign = std::get_if<cmd::AssignCommander>(&command.payload)) {
            if (auto* at = find(assign->army); at && at->pos_kind != PosKind::None)
                at->commander = assign->character;
        } else if (const auto* step = std::get_if<cmd::StepArmy>(&command.payload)) {
            auto* at = find(step->army);
            if (!at || at->pos_kind == PosKind::None)
                continue;
            if (step->kind == cmd::ArmyStepKind::Ready || step->kind == cmd::ArmyStepKind::RestEnd) {
                movement::complete_preparation(*at, step->kind, rules);
                continue;
            }
            if (at->pos_kind != PosKind::OnEdge)
                continue;
            if (step->kind == cmd::ArmyStepKind::Arrive && routes) {
                at->province = movement::arrival_province(world, *routes, *at);
                at->pos_kind = PosKind::InProvince;
            }
            at->supply_x100 = step->supply_x100;
        } else if (const auto* batch = std::get_if<cmd::ApplyArmyAttrition>(&command.payload)) {
            for (const auto& entry : batch->entries) {
                if (auto* at = find(entry.army); at && at->pos_kind != PosKind::None)
                    *at = attrition::aftermath(rules, *at, entry, batch->reason);
            }
        } else if (const auto* siege = std::get_if<cmd::AdvanceSiege>(&command.payload)) {
            for (const auto& loss : siege->losses) {
                if (auto* at = find(loss.army); at && at->pos_kind != PosKind::None)
                    *at = assault_report && assault_report->siege == siege->siege
                              ? assault::aftermath(rules, *at, loss.loss, *assault_report)
                              : attrition::after_losses(rules, *at, loss.loss);
            }
            assault_report = nullptr;
        } else if (const auto* disband = std::get_if<cmd::DisbandArmy>(&command.payload)) {
            if (auto* at = find(disband->army))
                at->pos_kind = PosKind::None;
        }
    }
    return units;
}

std::vector<Army> upkeep::payroll_rows(const World& world,
                                       const ArmyRules& rules,
                                       const Routes* routes,
                                       std::span<const Command> orders) {
    auto units = attrition::project_units(world, rules, routes, orders);
    std::erase_if(units,
                  [](const Army& unit) { return unit.pos_kind == PosKind::None || !upkeep_account(unit); });
    std::ranges::sort(units, {}, [](const Army& unit) { return std::pair{unit.province.value(), unit.id}; });
    return units;
}

}  // namespace pat::sim::army
