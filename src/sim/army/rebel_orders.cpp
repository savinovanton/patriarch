#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "attrition_internal.hpp"
#include "movement.hpp"
#include "upkeep_internal.hpp"

namespace pat::sim::army {
namespace {
bool aged_out(const Army& unit, const ArmyRules& rules, Date today) {
    const auto raised = unit.raised_on.ymd();
    const auto month = raised.month - 1 + rules.rebels_max_months;
    const auto year = raised.year + month / 12;
    const auto end_month = month % 12 + 1;
    const auto until =
        Date::from_ymd(year, end_month, std::min(raised.day, Date::days_in_month(year, end_month)));
    return today >= until;
}

bool moving_receipt(ArmyId id, std::span<const Command> commands) {
    return std::ranges::any_of(commands, [id](const Command& command) {
        const auto* step = std::get_if<cmd::StepArmy>(&command.payload);
        return step && step->army == id &&
               (step->kind == cmd::ArmyStepKind::Depart || step->kind == cmd::ArmyStepKind::Arrive);
    });
}

bool idle(const World& world,
          const Army& unit,
          std::span<const Army> units,
          std::span<const Command> commands) {
    const auto* before = world.find_army(unit.id);
    return unit.owner_kind == OwnerKind::Rebels && unit.pos_kind == PosKind::InProvince &&
           !(unit.flags & kArmyFlagMask) && before && before->pos_kind == unit.pos_kind &&
           before->province == unit.province && !world.find_army_orders(unit.id) &&
           !std::ranges::binary_search(world.army_index().contested, unit.province) &&
           !std::ranges::any_of(units,
                                [&](const Army& other) {
                                    return other.pos_kind == PosKind::InProvince &&
                                           other.province == unit.province &&
                                           hostile(unit.side(), other.side());
                                }) &&
           !moving_receipt(unit.id, commands);
}

class RebelOrdersSystem final : public System {
public:
    std::string_view name() const override { return "army.rebels.orders"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.economy_present() || !tick.content)
            return;
        const auto& rules = movement::rules_of(*tick.content);
        const auto* routes = tick.content->army_routes;
        auto units = attrition::project_units(world, rules, routes, tick.emitted);

        // Expiry also applies on edges. Earlier movement and supply receipts must finish first;
        // a unit already removed by one of those receipts must not receive another disband.
        for (auto& unit : units) {
            if (unit.owner_kind != OwnerKind::Rebels || unit.pos_kind == PosKind::None)
                continue;
            if (unit.size() < static_cast<std::uint64_t>(rules.rebels_dissolve_size) ||
                aged_out(unit, rules, tick.date)) {
                const cmd::DisbandArmy order{unit.id, cmd::ArmyDisbandReason::Dissolved};
                if (check_disband(world, rules, {}, order).empty()) {
                    tick.emit({{}, order});
                    unit.pos_kind = PosKind::None;
                }
                continue;
            }
            if (!tick.events.new_month || unit.pos_kind != PosKind::InProvince ||
                moving_receipt(unit.id, tick.emitted))
                continue;
            if (rules.rebels_control_monthly)
                tick.emit({{},
                           cmd::AdjustProvinceControl{
                               unit.province, core::Fixed32::from_int(rules.rebels_control_monthly)}});
            if (rules.rebels_unrest_monthly && tick.content->economy)
                tick.emit({{},
                           cmd::AdjustProvinceUnrest{unit.province,
                                                     core::Fixed32::from_int(rules.rebels_unrest_monthly)}});
            const auto count = static_cast<std::uint32_t>(unit.size() * rules.rebels_decay_pm / kPermille);
            if (count == 0)
                continue;
            const cmd::AttritionEntry entry{unit.id,
                                            distribute_losses(rules, unit.comp, count),
                                            0,
                                            unit.supply_x100,
                                            0,
                                            0,
                                            unit.pay_arrears_months};
            tick.emit({{}, cmd::ApplyArmyAttrition{unit.province, cmd::AttritionReason::Supply, {entry}}});
            unit = attrition::aftermath(rules, unit, entry);
            if (unit.pos_kind != PosKind::None &&
                unit.size() < static_cast<std::uint64_t>(rules.rebels_dissolve_size)) {
                tick.emit({{}, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}});
                unit.pos_kind = PosKind::None;
            }
        }

        std::vector<ArmyId> committed;
        for (const auto& unit : units) {
            if (!is_weekly_slot(unit.id, tick.date) || !idle(world, unit, units, tick.emitted) ||
                std::ranges::find(committed, unit.id) != committed.end())
                continue;
            const Army* partner = nullptr;
            for (const auto& other : units) {
                if (other.id == unit.id || other.province != unit.province ||
                    std::ranges::find(committed, other.id) != committed.end() ||
                    !idle(world, other, units, tick.emitted) ||
                    unit.size() + other.size() > static_cast<std::uint64_t>(rules.limits_max_size))
                    continue;
                const auto* lead = &unit;
                const auto* from = &other;
                if (std::pair{from->raised_on, from->id} < std::pair{lead->raised_on, lead->id})
                    std::swap(lead, from);
                if (!check_merge(world, rules, {}, {lead->id, from->id}).empty())
                    continue;
                if (!partner ||
                    std::pair{other.raised_on, other.id} < std::pair{partner->raised_on, partner->id})
                    partner = &other;
            }
            if (partner) {
                const auto* lead = &unit;
                if (std::pair{partner->raised_on, partner->id} < std::pair{unit.raised_on, unit.id})
                    lead = partner;
                tick.emit({{}, cmd::MergeArmies{lead->id, lead == &unit ? partner->id : unit.id}});
                committed.push_back(unit.id);
                committed.push_back(partner->id);
                continue;
            }
            // This 28-day slot contains the army's weekly slot, including dates before the epoch.
            const auto slot = static_cast<std::uint32_t>((tick.date.days() % 28 + 28) % 28);
            if (!routes || unit.id % 28U != slot ||
                unit.size() < static_cast<std::uint64_t>(rules.rebels_move_min_size))
                continue;
            const auto target = routes->rebel_destination(world, rules, unit);
            const cmd::OrderMove order{unit.id, target, 0};
            if (target.valid() && check_move(world, rules, routes, {}, order).empty()) {
                tick.emit({{}, order});
                committed.push_back(unit.id);
            }
        }
    }
};
}  // namespace

void install_army_rebel_orders(Simulation& simulation) {
    simulation.add_system(std::make_unique<RebelOrdersSystem>());
}
}  // namespace pat::sim::army
