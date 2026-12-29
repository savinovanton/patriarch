#include "pat/game/army_view.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/march_time.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/text.hpp"

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;

ui::ArmySupplyView supply_view(const ArmyContext& context,
                               const SupplyForecast& forecast,
                               const economy::Breakdown& capacity,
                               const economy::Breakdown& attrition) {
    ui::ArmySupplyView view;
    view.limit = forecast.pool.limit;
    view.need = forecast.pool.need;
    view.shortage_pm = forecast.pool.shortage_pm;
    view.tomorrow_x100 = forecast.next.supply_x100;
    view.days_to_losses = forecast.next.days_to_attrition;
    view.capacity = army_explanation(context, capacity);
    view.attrition = army_explanation(context, attrition);
    return view;
}
}  // namespace

std::optional<ui::ArmySupplyView>
build_army_supply_view(const ArmyContext& context, sim::army::ArmyId id, sim::ProvinceId target) {
    if (!own_army(context, id) || !context.rules.army_routes || !visible_army_supply(context, target))
        return std::nullopt;
    sim::economy::Breakdown capacity, attrition;
    const auto forecast = sim::army::supply_forecast(context.world,
                                                     military_rules(context),
                                                     *context.rules.army_routes,
                                                     id,
                                                     target,
                                                     &capacity,
                                                     &attrition);
    return forecast ? std::optional{supply_view(context, *forecast, capacity, attrition)} : std::nullopt;
}

std::optional<ui::ArmyMoveView>
build_army_move_view(const ArmyContext& context, sim::army::ArmyId id, sim::ProvinceId target) {
    const auto* unit = own_army(context, id);
    if (!unit)
        return std::nullopt;
    const auto& rules = military_rules(context);
    ui::ArmyMoveView view;
    view.target = target.value();
    view.destination = army_province(context, target);
    const auto reasons =
        check_move(context.world, rules, context.rules.army_routes, context.viewer, {id, target, 0});
    view.denial = army_denial(context, reasons);
    if (!reasons.empty() || !context.rules.army_routes)
        return view;
    const auto& routes = *context.rules.army_routes;
    const auto departure = context.world.today() + 1;
    const auto march = march_forecast(context.world, rules, routes, *unit, target, departure);
    if (!march)
        return view;
    view.days = march->days;
    view.arrival = format_date(context.loc, departure + march->days);
    view.end_supply_x100 = march->supply_x100;
    const auto path = routes.find(context.world, *unit, unit->province, target);
    if (march->committed_days) {
        view.first_leg_days = *march->committed_days;
        economy::Breakdown committed;
        committed.begin(march_term::kTotal, economy::Unit::Score, *march->committed_days);
        view.first_leg = army_explanation(context, committed);
        view.first_leg.note = context.loc.format("ui.army.move.committed");
    } else if (path && path.value().size() > 1) {
        const auto next = path.value()[1];
        if (const auto* edge = routes.edge(unit->province, next)) {
            economy::Breakdown first_leg;
            const auto time =
                march_time(rules, unit->comp, *edge, routes.terrain(next), departure, &first_leg);
            view.first_leg_days = time.days;
            view.limiting_branch = context.loc.format(branch_key(limiting_branch(rules, unit->comp)));
            view.speed = context.loc.format("ui.army.move.speed",
                                            {loc::Arg("value", format_decimal(context.loc, time.v_road, 3))});
            view.first_leg = army_explanation(context, first_leg);
        }
    }
    auto arrival = *unit;
    arrival.supply_x100 = march->supply_x100;
    if (visible_army_supply(context, target)) {
        economy::Breakdown capacity, attrition;
        if (auto forecast =
                supply_forecast(context.world, rules, routes, id, target, &capacity, &attrition)) {
            forecast->next = supply_step(rules, forecast->pool, arrival);
            view.supply = supply_view(context, *forecast, capacity, attrition);
        }
    }
    for (const auto defender_id : context.world.armies_in(target)) {
        const auto* defender = visible_army(context, defender_id);
        if (!defender || defender->owner_kind != OwnerKind::Rebels ||
            defender->pos_kind != PosKind::InProvince || defender->expired(context.world.today()))
            continue;
        BattleContext battle_context;
        battle_context.terrain = routes.terrain(target);
        battle_context.martial = {battle::commander_martial(context.world, arrival.commander),
                                  battle::commander_martial(context.world, defender->commander)};
        economy::Breakdown probability;
        const auto estimate =
            estimate_battle(rules, arrival, *defender, battle_context, nullptr, nullptr, &probability);
        view.victory_pm = estimate.p_win_pm;
        view.probability = army_explanation(context, probability);
        break;
    }
    return view;
}

}  // namespace pat::game
