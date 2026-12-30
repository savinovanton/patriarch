// E16-T07. Orders store the unconsumed suffix (at most one page) of a route to the first
// waypoint. The edge under way belongs to the army, so a new order never teleports a marching unit.
#include "movement.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/march_time.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace pat::sim::army {
namespace {
using D = ArmyDenial;
using Kind = cmd::ArmyStepKind;
using movement::rules_of;

ProvinceId anchor(const Army& army) {
    return army.pos_kind == PosKind::OnEdge ? army.to : army.province;
}

void store_orders(World& world, const Orders& queue) {
    if (queue.count != 0) {
        PAT_VERIFY(world.set_army_orders(queue));
    } else if (world.find_army_orders(queue.army)) {
        PAT_VERIFY(world.clear_army_orders(queue.army));
    }
}

// One search on the original order, then only when a page ends, a waypoint changes or the
// next province closes. Path slots are world indices, not graph node numbers.
Denial route(const World& world,
             const Routes& routes,
             const Army& army,
             ProvinceId from,
             ProvinceId target,
             Orders& queue) {
    const auto path = routes.find(world, army, from, target);
    if (!path) {
        switch (path.error().reason) {
            case PathFailure::TargetNotAllowed:
                return {D::ForeignTerritory, target.value()};
            case PathFailure::BadNode:
                return {D::UnknownProvince, target.value()};
            case PathFailure::Disconnected:
            case PathFailure::NoPath:
                return {D::NoPath, target.value()};
        }
    }
    const auto& nodes = path.value();
    if (nodes.size() < 2)
        return {D::BadArgument};
    queue.path = {};
    queue.path_pos = 0;
    queue.path_len = static_cast<std::uint8_t>(std::min(nodes.size() - 1, queue.path.size()));
    for (std::size_t i = 0; i < queue.path_len; ++i) {
        const auto index = nodes[i + 1].index();
        if (index > std::numeric_limits<std::uint16_t>::max())
            return {D::NoPath, target.value()};
        queue.path[i] = static_cast<std::uint16_t>(index);
    }
    return {};
}

std::optional<cmd::StepArmy>
departure(const Routes& routes, const ArmyRules& rules, const Army& army, const Orders& queue, Date today) {
    if (queue.path_pos >= queue.path_len)
        return std::nullopt;
    const auto to = ProvinceId(queue.path[queue.path_pos]);
    const auto eta = movement::edge_arrival(routes, rules, army, to, today);
    if (!eta)
        return std::nullopt;
    return cmd::StepArmy{army.id, Kind::Depart, to, *eta, army.supply_x100};
}

struct OrderPlan {
    Orders queue;
    std::optional<cmd::StepArmy> depart;
};

Denial plan_order(const World& world,
                  const Routes& routes,
                  const ArmyRules& rules,
                  const Army& army,
                  const cmd::OrderMove& order,
                  OrderPlan& plan) {
    auto& queue = plan.queue;
    queue.army = army.id;
    if (order.append > 1)
        return {D::BadArgument};
    if (!world.exists(order.target))
        return {D::UnknownProvince, order.target.value()};
    const auto start = anchor(army);
    if (!order.append && order.target == start)
        return {};  // Cancel the remaining waypoints. The current edge still ends normally.
    if (order.append) {
        if (const auto* old = world.find_army_orders(army.id)) {
            if (old->count == kMaxQueuedOrders)
                return {D::TableFull, static_cast<std::int64_t>(kMaxQueuedOrders)};
            const auto prior = old->items[old->count - 1];
            if (prior.kind != OrderKind::Move)
                return {D::NotIdle};
            if (const auto error = route(world, routes, army, prior.target, order.target, queue);
                error.code != D::None)
                return error;
            queue = *old;
            queue.items[queue.count++] = {OrderKind::Move, order.target};
            return {};
        }
    }
    if (const auto error = route(world, routes, army, start, order.target, queue); error.code != D::None)
        return error;
    queue.items[0] = {OrderKind::Move, order.target};
    queue.count = 1;
    if (army.pos_kind == PosKind::InProvince) {
        plan.depart = departure(routes, rules, army, queue, world.today());
        if (!plan.depart)
            return {D::NoPath, order.target.value()};
    }
    return {};
}

void leave(World& world, Orders queue, const cmd::StepArmy& step) {
    ++queue.path_pos;
    store_orders(world, queue);
    PAT_VERIFY(world.march_army(step.army, step.to, step.arrive_on));
}

std::int32_t march_supply(std::int32_t supply, const ArmyRules& rules, std::int32_t days) {
    return static_cast<std::int32_t>(
        std::max<std::int64_t>(0, supply - std::int64_t{rules.movement_march_drain_x100} * days));
}

cmd::StepArmy marching(const Army& army, const ArmyRules& rules, Date boundary) {
    const auto remaining = march_supply(army.supply_x100, rules, 1);
    return {army.id,
            army.arrive_on <= boundary ? Kind::Arrive : Kind::Depart,
            army.to,
            army.arrive_on,
            remaining};
}

// Compute the exact next page both for the command producer and at the command boundary.
// A newly blocked destination stops the army at its last legal province.
struct Arrival {
    Army unit;
    Orders queue;
};

Arrival land(const World& world,
             const ArmyRules& rules,
             const Routes& routes,
             const Army& army,
             const cmd::StepArmy& step,
             Date boundary) {
    Arrival result{army, {}};
    auto& unit = result.unit;
    unit.pos_kind = PosKind::InProvince;
    unit.to = {};
    unit.arrive_on = kNoDate;
    unit.supply_x100 = step.supply_x100;
    auto& queue = result.queue;
    queue.army = unit.id;
    unit.province = movement::arrival_province(world, routes, army);
    if (unit.province != army.to)
        return result;
    const auto* old = world.find_army_orders(army.id);
    if (!old || old->items[0].kind != OrderKind::Move ||
        (unit.flags & (kArmyTraining | kArmyResting | kArmyUnreliable)))
        return result;
    auto next = *old;
    while (next.count && next.items[0].kind == OrderKind::Move && next.items[0].target == unit.province) {
        std::move(next.items.begin() + 1, next.items.begin() + next.count, next.items.begin());
        next.items[--next.count] = {};
        next.path = {};
        next.path_pos = next.path_len = 0;
    }
    if (!next.count || next.items[0].kind != OrderKind::Move)
        return result;
    const auto target = next.items[0].target;
    if (!routes.passage_allowed(world, unit, target))
        return result;
    if (next.path_pos == next.path_len ||
        !routes.passage_allowed(world, unit, ProvinceId(next.path[next.path_pos]))) {
        if (route(world, routes, unit, unit.province, target, next).code != D::None)
            return result;
    }
    if (departure(routes, rules, unit, next, boundary))
        queue = next;
    return result;
}

class MovementSystem final : public System {
public:
    std::string_view name() const override { return "army.move"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& context) override {
        if (!world.army_enabled() || !context.content || !context.content->army_routes)
            return;
        const auto& rules = rules_of(*context.content);
        const auto boundary = world.today() + 1;
        for (const auto id : world.army_index().moving) {
            const auto& army = *world.find_army(id);
            if (army.expired(world.today()))
                continue;
            const auto step = marching(army, rules, boundary);
            // Continuing on the same edge carries only the daily supply debit.
            // Keep the original arrival date across changes of season.
            if (step.kind == Kind::Arrive || step.supply_x100 != army.supply_x100)
                context.emit({{}, step});
        }
    }
};

bool valid_step(const World& world,
                const Army& unit,
                const cmd::StepArmy& step,
                const CommandContent& content) {
    if (step.kind == Kind::Ready || step.kind == Kind::RestEnd) {
        const auto flag = step.kind == Kind::Ready ? kArmyTraining : kArmyResting;
        return (unit.flags & flag) != 0 && unit.ready_on <= world.today() && step.to == ProvinceId{} &&
               step.arrive_on == kNoDate && step.supply_x100 == unit.supply_x100;
    }
    const auto* routes = content.army_routes;
    if (!routes)
        return false;
    const auto& rules = rules_of(content);
    if (unit.pos_kind == PosKind::OnEdge) {
        return routes->edge(unit.province, unit.to) != nullptr &&
               step == marching(unit, rules, world.today());
    }
    const auto* queue = world.find_army_orders(unit.id);
    return step.kind == Kind::Depart && unit.pos_kind == PosKind::InProvince && queue &&
           queue->items[0].kind == OrderKind::Move &&
           !std::ranges::binary_search(world.army_index().contested, unit.province) &&
           !(unit.flags & (kArmyTraining | kArmyResting | kArmyUnreliable)) &&
           routes->passage_allowed(world, unit, step.to) &&
           routes->passage_allowed(world, unit, queue->items[0].target) &&
           departure(*routes, rules, unit, *queue, world.today()) == step;
}

}  // namespace

std::optional<MarchForecast> march_forecast(const World& world,
                                            const ArmyRules& rules,
                                            const Routes& routes,
                                            const Army& army,
                                            ProvinceId target,
                                            Date departure_date) {
    if ((army.pos_kind != PosKind::InProvince && army.pos_kind != PosKind::OnEdge) ||
        (army.flags & (kArmyTraining | kArmyResting | kArmyUnreliable)) || !is_sane_date(departure_date) ||
        army.supply_x100 < 0 || army.supply_x100 > 10000 || rules.movement_march_drain_x100 < 0 ||
        army.expired(departure_date))
        return std::nullopt;

    auto unit = army;
    auto today = departure_date;
    std::optional<std::int32_t> committed;
    if (unit.pos_kind == PosKind::OnEdge) {
        if (departure_date != world.today() + 1 || !routes.edge(unit.province, unit.to) ||
            !is_sane_date(unit.arrive_on))
            return std::nullopt;
        // The accepted opening StepArmy precedes the external replacement order.
        const auto step = marching(unit, rules, departure_date);
        unit.supply_x100 = step.supply_x100;
        if (step.kind == Kind::Arrive) {
            const auto opening = land(world, rules, routes, army, step, departure_date);
            unit = opening.unit;
            // Like the remaining route forecast, this projects movement alone;
            // hidden or future combat must not change a private route preview.
            if (opening.queue.count) {
                if (const auto next = departure(routes, rules, unit, opening.queue, departure_date)) {
                    unit.pos_kind = PosKind::OnEdge;
                    unit.to = next->to;
                    unit.arrive_on = next->arrive_on;
                }
            }
        }
        committed = 0;
        if (unit.pos_kind == PosKind::OnEdge) {
            if (unit.arrive_on < departure_date || movement::arrival_province(world, routes, unit) != unit.to)
                return std::nullopt;
            committed = unit.arrive_on - departure_date;
            unit.supply_x100 = march_supply(unit.supply_x100, rules, *committed);
            today = unit.arrive_on;
            unit.province = unit.to;
            unit.pos_kind = PosKind::InProvince;
            unit.to = {};
            unit.arrive_on = kNoDate;
        }
    }
    // Live orders retain at most one page. Renew at precisely the same boundaries: a
    // shortest suffix can choose another tie after its origin changes.
    do {
        const auto path = routes.find(world, unit, unit.province, target);
        if (!path || path.value().empty())
            return std::nullopt;
        const auto& nodes = path.value();
        if (unit.province == target)
            return MarchForecast{today - departure_date, unit.supply_x100, committed};
        if (nodes.size() < 2)
            return std::nullopt;
        const auto count = std::min(nodes.size() - 1, std::size_t{kMaxPathSteps});
        for (std::size_t i = 1; i <= count; ++i) {
            // Stored live orders use 16-bit province indices.
            if (nodes[i].index() > std::numeric_limits<std::uint16_t>::max())
                return std::nullopt;
            const auto arrival = movement::edge_arrival(routes, rules, unit, nodes[i], today);
            if (!arrival || *arrival <= today)
                return std::nullopt;
            unit.supply_x100 = march_supply(unit.supply_x100, rules, *arrival - today);
            unit.province = nodes[i];
            today = *arrival;
        }
    } while (unit.province != target);
    return MarchForecast{today - departure_date, unit.supply_x100, committed};
}

std::optional<Date> movement::edge_arrival(
    const Routes& routes, const ArmyRules& rules, const Army& army, ProvinceId to, Date today) {
    const auto* edge = routes.edge(army.province, to);
    if (!edge)
        return std::nullopt;
    const auto days = march_time(rules, army.comp, *edge, routes.terrain(to), today).days;
    if (days > kSaneDateLimit - today.days())
        return std::nullopt;
    return today + days;
}

void movement::complete_preparation(Army& unit, Kind kind, const ArmyRules& rules) {
    PAT_VERIFY(kind == Kind::Ready || kind == Kind::RestEnd);
    const auto flag = kind == Kind::Ready ? kArmyTraining : kArmyResting;
    unit.flags = static_cast<std::uint8_t>(unit.flags & ~flag);
    if (!(unit.flags & (kArmyTraining | kArmyResting)))
        unit.ready_on = kNoDate;
    if (kind == Kind::Ready)
        unit.quality = static_cast<std::uint8_t>(rules.muster_quality_trained);
}

ProvinceId movement::arrival_province(const World& world, const Routes& routes, const Army& army) {
    return routes.passage_allowed(world, army, army.to) ? army.to : army.province;
}

std::vector<Command> movement::arrival_departures(const World& world,
                                                  const CommandContent& content,
                                                  std::span<const LoggedCommand> opening) {
    std::vector<Command> result;
    for (const auto& entry : opening) {
        const auto* step = std::get_if<cmd::StepArmy>(&entry.command.payload);
        if (!entry.accepted() || !step || step->kind != Kind::Arrive)
            continue;
        const auto* unit = world.find_army(step->army);
        if (!unit || unit->pos_kind != PosKind::InProvince)
            continue;
        // A later arrival can have cancelled this army's queue in a contested province.
        const auto* queue = world.find_army_orders(unit->id);
        if (!queue || queue->items[0].kind != OrderKind::Move)
            continue;
        const auto next = departure(*content.army_routes, rules_of(content), *unit, *queue, world.today());
        if (next)
            result.push_back({{}, *next});
    }
    return result;
}

Denials check_move(const World& world,
                   const ArmyRules& rules,
                   const Routes* routes,
                   DynastyId actor,
                   const cmd::OrderMove& order) {
    auto errors = movement::check_actor(world, actor, order.army);
    if (!errors.empty())
        return errors;
    if (!routes)
        return {{D::NoPath, order.target.value()}};
    OrderPlan plan;
    const auto denial = plan_order(world, *routes, rules, *world.find_army(order.army), order, plan);
    if (denial.code != D::None)
        errors.push_back(denial);
    return errors;
}

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::OrderMove& order,
                                                  const CommandContent& content) {
    return verdict(check_move(world, rules_of(content), content.army_routes, actor, order));
}

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::StepArmy& step,
                                                  const CommandContent& content) {
    if (actor.valid())
        return verdict({{D::NotSystem}});
    if (!world.army_enabled())
        return verdict({{D::ArmyOff}});
    const auto* unit = world.find_army(step.army);
    if (!unit)
        return verdict({{D::UnknownArmy}});
    if (!valid_step(world, *unit, step, content))
        return verdict({{D::BadArgument}});
    return core::Result<void, CommandError>::ok();
}

void apply_command(World& world, const cmd::OrderMove& order, const CommandContent& content) {
    OrderPlan plan;
    const auto error =
        plan_order(world, *content.army_routes, rules_of(content), *world.find_army(order.army), order, plan);
    PAT_VERIFY(error.code == D::None);
    if (plan.depart)
        leave(world, plan.queue, *plan.depart);
    else
        store_orders(world, plan.queue);
}

void apply_command(World& world, const cmd::StepArmy& step, const CommandContent& content) {
    auto unit = *world.find_army(step.army);
    switch (step.kind) {
        case Kind::Ready:
        case Kind::RestEnd: {
            movement::complete_preparation(unit, step.kind, rules_of(content));
            PAT_VERIFY(world.update_army(unit));
            break;
        }
        case Kind::Depart:
            if (unit.pos_kind == PosKind::OnEdge) {
                unit.supply_x100 = step.supply_x100;
                PAT_VERIFY(world.update_army(unit));
            } else {
                leave(world, *world.find_army_orders(unit.id), step);
            }
            break;
        case Kind::Arrive: {
            const auto next = land(world, rules_of(content), *content.army_routes, unit, step, world.today());
            PAT_VERIFY(world.update_army(next.unit));
            const auto here = next.unit.province;
            if (std::ranges::binary_search(world.army_index().contested, here)) {
                // T09 consumes the contested index. Stop an earlier arrival as well as this one.
                for (const auto id : world.armies_in(here)) {
                    if (const auto* orders = world.find_army_orders(id);
                        orders && orders->items[0].kind == OrderKind::Move)
                        PAT_VERIFY(world.clear_army_orders(id));
                }
            } else {
                store_orders(world, next.queue);
            }
            break;
        }
    }
}

void install_army_movement_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<MovementSystem>());
}

}  // namespace pat::sim::army
