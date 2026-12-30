#include "pat/game/army_view.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <string_view>

#include "army_orders.hpp"

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;
using loc::Arg;

std::string location(const ArmyContext& ctx, const Army& unit) {
    if (unit.pos_kind == PosKind::OnFront)
        return ctx.loc.format(kNorthFrontKey);
    if (unit.pos_kind == PosKind::OnEdge)
        return ctx.loc.format("ui.army.view.march",
                              {Arg("from", army_province(ctx, unit.province)),
                               Arg("to", army_province(ctx, unit.to)),
                               Arg("date", format_date(ctx.loc, unit.arrive_on))});
    return army_province(ctx, unit.province);
}

std::string active_orders(const ArmyContext& ctx, const Army& unit) {
    if (unit.pos_kind == PosKind::OnFront)
        return ctx.loc.format("ui.army.view.deployed");
    const auto* orders = ctx.world.find_army_orders(unit.id);
    if (unit.pos_kind == PosKind::InProvince) {
        const auto* siege = ctx.world.find_siege_at(unit.province);
        if (siege && (siege->lead_army == unit.id ||
                      (orders && orders->count && orders->items[0].kind == OrderKind::Siege)))
            return ctx.loc.format(siege->assault_ordered == Siege::kAssaultOrdered
                                      ? "ui.army.view.assault_queued"
                                      : "ui.army.siege");
    }
    if (orders && orders->count && orders->items[0].kind == OrderKind::Move)
        return ctx.loc.format("ui.army.view.target",
                              {Arg("place", army_province(ctx, orders->items[0].target))});
    if (unit.pos_kind == PosKind::OnEdge)
        return ctx.loc.format("ui.army.view.target", {Arg("place", army_province(ctx, unit.to))});
    return ctx.loc.format("ui.army.view.idle");
}

ui::RegimentRow regiment_row(const ArmyContext& ctx, const Army& unit) {
    ui::RegimentRow row;
    row.id = unit.id;
    row.title = ctx.loc.format("ui.army.order.regiment", {Arg("id", unit.id)});
    row.owner = army_owner(ctx, unit.side());
    row.location = location(ctx, unit);
    row.commander = army_person(ctx, unit.commander);
    row.orders = active_orders(ctx, unit);
    row.composition = unit.comp;
    row.strength = unit.size();
    row.morale_x100 = unit.morale_x100;
    row.supply_x100 = unit.supply_x100;
    row.arrears_months = unit.pay_arrears_months;
    if (unit.flags & (kArmyTraining | kArmyResting))
        row.warnings.push_back(
            ctx.loc.format(unit.flags & kArmyTraining ? "ui.army.view.training" : "ui.army.view.rest",
                           {Arg("date", format_date(ctx.loc, unit.ready_on))}));
    if (unit.flags & kArmyUnreliable)
        row.warnings.push_back(ctx.loc.format("army.denial.unreliable"));
    if (row.arrears_months)
        row.warnings.push_back(ctx.loc.format("ui.army.view.arrears", {Arg("n", row.arrears_months)}));
    if (unit.pos_kind != PosKind::OnFront &&
        unit.supply_x100 < military_rules(ctx).supply_attrition_below_x100)
        row.warnings.push_back(ctx.loc.format("ui.army.view.shortage"));
    if (unit.tag == ArmyTag::Levy)
        row.warnings.push_back(
            ctx.loc.format("ui.army.view.levy", {Arg("date", format_date(ctx.loc, unit.levy_until))}));
    return row;
}

std::string composition(const ArmyContext& ctx, const Army& unit) {
    std::string result;
    for (std::size_t k = 0; k < unit.comp.size(); ++k) {
        if (!unit.comp[k])
            continue;
        if (!result.empty())
            result += " · ";
        result += ctx.loc.format(
            "ui.army.view.branch",
            {Arg("name", ctx.loc.format(branch_key(static_cast<Branch>(k)))), Arg("n", unit.comp[k])});
    }
    return result;
}

void reports(const ArmyContext& ctx, const Army& unit, ui::ArmySnapshot& panel) {
    const auto& log = ctx.world.army().battle_log;
    for (auto it = log.rbegin(); it != log.rend(); ++it) {
        const auto& battle = *it;
        const auto& sides = battle.sides;
        const auto side = std::ranges::find(sides, unit.id, &BattleSide::army);
        if (side == sides.end() || !visible_battle(ctx, battle))
            continue;
        auto& row = panel.reports.emplace_back();
        row.id = std::to_string(battle.seq);
        row.title = ctx.loc.format("ui.army.view.battle",
                                   {Arg("place", army_province(ctx, battle.province)),
                                    Arg("date", format_date(ctx.loc, battle.date))});
        row.victory = sides[battle.winner_side].army == unit.id;
        // A siege report is tied to the lead regiment but records the combined force's losses.
        row.summary = ctx.loc.format(battle.kind == BattleKind::Assault ? "ui.army.view.assault_losses"
                                                                        : "ui.army.view.losses",
                                     {Arg("n", army_size(side->losses))});
    }
}

}  // namespace

ui::ArmyListView build_army_list_view(const ArmyContext& ctx) {
    ui::ArmyListView view;
    if (!army_available(ctx))
        return view;
    view.available = true;
    const auto& rules = military_rules(ctx);
    for (const auto& unit : ctx.world.army().armies) {
        if (!army_belongs_to_viewer(ctx, unit))
            continue;
        view.units.push_back(regiment_row(ctx, unit));
        view.troops += unit.size();
        view.upkeep_kop += army_upkeep(rules, unit);
    }
    return view;
}

std::optional<ui::ArmyView>
build_army_view(const ArmyContext& ctx, ArmyId id, const ArmySelection& selection) {
    const auto* unit = own_army(ctx, id);
    if (!unit)
        return std::nullopt;
    ui::ArmyView view;
    view.row = regiment_row(ctx, *unit);
    view.quality = unit->quality;
    view.experience = unit->experience;
    view.on_front = unit->pos_kind == PosKind::OnFront;
    economy::Breakdown monthly;
    view.upkeep_kop = army_upkeep(military_rules(ctx), *unit, &monthly);
    view.upkeep = army_explanation(ctx, monthly);
    if (unit->pos_kind == PosKind::InProvince) {
        view.supply = build_army_supply_view(ctx, id, unit->province);
        if (const auto* siege = ctx.world.find_siege_at(unit->province))
            view.siege = build_siege_view(ctx, siege->id);
    }

    auto& panel = view.panel;
    panel.regiment = std::to_string(id);
    panel.revision = selection.revision;
    panel.title = view.row.title;
    panel.subtitle = view.row.owner + " · " + view.row.location;
    static_assert(kMaxArmySize <= std::numeric_limits<int>::max());
    panel.strength = static_cast<int>(view.row.strength);
    panel.morale = view.row.morale_x100 / 100;
    panel.supply = view.row.supply_x100 / 100;
    panel.composition = composition(ctx, *unit);
    panel.commander = build_commander_view(ctx, id);
    if (panel.commander)
        view.row.commander = panel.commander->name;
    panel.commander_summary = view.row.commander;
    panel.order_subtitle = view.row.orders;
    reports(ctx, *unit, panel);
    fill_army_orders(ctx, id, selection, view);
    return view;
}

}  // namespace pat::game
