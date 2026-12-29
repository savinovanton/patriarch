#include "pat/sim/army/advisor.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <utility>
#include <variant>

#include "advisor_muster.hpp"
#include "battle_internal.hpp"
#include "front_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
namespace {
using Threat = ArmySnapshot::Threat;

// Only commands for this side can reveal where its own relief forces are headed.
struct Commitments {
    std::vector<ArmyId> busy;
    std::vector<ProvinceId> covered;
    std::vector<ProvinceId> pending_sites;
    bool deployed = false;
    bool mustering = false;
};

Commitments commitments(const World& world, Owner owner, std::span<const Command> pending) {
    Commitments result;
    for (const auto& unit : world.army().armies) {
        if (unit.side() != owner)
            continue;
        if (unit.pos_kind == PosKind::OnFront)
            result.deployed = true;
        if (const auto* orders = world.find_army_orders(unit.id); orders && orders->count) {
            result.covered.push_back(orders->items[0].target);
        }
    }
    const auto owns = [&](ArmyId id) {
        const auto* row = world.find_army(id);
        return row && row->side() == owner;
    };
    for (const auto& command : pending) {
        if (const auto* move = std::get_if<cmd::OrderMove>(&command.payload)) {
            if (owns(move->army)) {
                result.busy.push_back(move->army);
                result.covered.push_back(move->target);
                result.pending_sites.push_back(move->target);
            }
        } else if (const auto* siege = std::get_if<cmd::OrderSiege>(&command.payload)) {
            if (owns(siege->army)) {
                result.busy.push_back(siege->army);
                result.covered.push_back(siege->province);
                result.pending_sites.push_back(siege->province);
            }
        } else if (const auto* front = std::get_if<cmd::AssignToFront>(&command.payload)) {
            if (owns(front->army)) {
                result.busy.push_back(front->army);
                result.deployed = true;
            }
        } else if (const auto* release = std::get_if<cmd::DisbandArmy>(&command.payload)) {
            if (owns(release->army))
                result.busy.push_back(release->army);
        } else if (const auto* recruit = std::get_if<cmd::RaiseArmy>(&command.payload)) {
            if (recruit->owner_kind == owner.kind && recruit->dynasty == owner.dynasty)
                result.mustering = true;
        } else if (const auto* advance = std::get_if<cmd::AdvanceSiege>(&command.payload)) {
            result.pending_sites.push_back(advance->province);
        } else if (const auto* battle = std::get_if<cmd::ResolveBattle>(&command.payload)) {
            if (battle->report)
                result.pending_sites.push_back(battle->report->province);
        }
    }
    return result;
}

void visible_sites(ArmySnapshot& facts, const World& world, const Routes& routes, const Commitments& queued) {
    const auto& graph = routes.graph();
    const auto site = [&](ProvinceId province) {
        Threat threat;
        threat.province = province;
        threat.terrain = routes.terrain(province);
        threat.relevant =
            facts.owner.kind == OwnerKind::Crown || owns_army_province(world, facts.owner, province);
        threat.covered = std::ranges::find(queued.covered, province) != queued.covered.end() ||
                         std::ranges::binary_search(world.army_index().contested, province) ||
                         world.find_siege_at(province);
        return threat;
    };
    for (const auto& army : world.army().armies) {
        if (army.owner_kind != OwnerKind::Rebels || army.pos_kind != PosKind::InProvince ||
            !army_visible(world, facts.owner, army, &graph))
            continue;
        auto threat = site(army.province);
        threat.rebels = army;
        threat.martial = battle::commander_martial(world, army.commander);
        facts.threats.push_back(threat);
    }
    for (const auto& fort : world.army().fortresses) {
        if (fort.holder != FortHolder::Rebels ||
            !army_province_visible(world, facts.owner, fort.province, &graph) ||
            std::ranges::find(facts.threats, fort.province, &Threat::province) != facts.threats.end())
            continue;
        auto threat = site(fort.province);
        threat.fort = fort;
        facts.threats.push_back(threat);
    }
    std::ranges::stable_sort(facts.threats, {}, &Threat::province);
}

void available_assaults(ArmySnapshot& facts,
                        const World& world,
                        const ArmyRules& rules,
                        const Routes& routes,
                        const Commitments& queued) {
    for (auto& site : facts.threats) {
        if (!site.relevant || !site.fort || site.rebels || site.fort->wall_pm > rules.siege_breach_wall ||
            std::ranges::binary_search(world.army_index().contested, site.province) ||
            std::ranges::find(queued.pending_sites, site.province) != queued.pending_sites.end())
            continue;
        const auto* siege = world.find_siege_at(site.province);
        if (!siege || siege->side() != facts.owner || std::ranges::any_of(queued.busy, [&](ArmyId id) {
                const auto* unit = world.find_army(id);
                return unit && unit->side() == facts.owner && unit->pos_kind == PosKind::InProvince &&
                       unit->province == site.province;
            }))
            continue;
        const cmd::OrderSiege order{siege->lead_army, site.province, 2};
        if (!check_siege(world, facts.owner.dynasty, order, &rules).empty())
            continue;
        const auto forecast = assault_forecast(world, rules, siege->id, &routes);
        if (forecast)
            site.assault = ArmySnapshot::Assault{siege->lead_army, forecast->p_win_pm};
    }
}

bool requested(const World& world, const ArmyRules& rules, ArmySnapshot& facts) {
    const auto owner = facts.owner;
    const auto* front = world.find_front(kNorthFront);
    if (!front || front->state != FrontState::War || front->call_since == kNoDate)
        return false;
    facts.protect_house = world.crisis_suspicion_x100(owner.dynasty) >= rules.ai_front_suspicion * 100;
    return facts.protect_house || world.court_favor_x100(owner.dynasty) < rules.ai_front_favor * 100;
}

// The first crown contingent answers the call as before. A second is justified only
// by a shortfall against the next month's mean assault, including allied commitments.
bool crown_needs_contingent(const World& world, const ArmyRules& rules, std::span<const Command> pending) {
    const auto projection = front::projected_forces(world, rules, nullptr, pending, world.today() + 1);
    auto front = projection.row;
    if (front.state != FrontState::War || front.call_since == kNoDate || front.pressure_x100 < 5000)
        return false;
    const auto forces = front::contingent(world, front, projection.units);
    const auto crown_count = std::ranges::count_if(
        forces, [](const FrontForce& force) { return force.unit->owner_kind == OwnerKind::Crown; });
    if (crown_count == 0)
        return true;
    if (crown_count >= 2)
        return false;
    // Starting at zero prevents the pressure cap at 100 from hiding a real deficit.
    // Digit 500 removes random noise; front_math owns enemy pull and total defence.
    front.pressure_x100 = 0;
    return front_month(rules, front, forces, 500).next.pressure_x100 > 0;
}

void available_units(ArmySnapshot& facts,
                     const World& world,
                     const ArmyRules& rules,
                     const Commitments& queued) {
    const auto actor = facts.owner.dynasty;
    for (const auto& unit : world.army().armies) {
        if (unit.side() != facts.owner || unit.tag == ArmyTag::Guard ||
            unit.pos_kind != PosKind::InProvince || unit.expired(facts.departure) ||
            world.find_army_orders(unit.id) || std::ranges::find(queued.busy, unit.id) != queued.busy.end() ||
            !movement::check_actor(world, actor, unit.id).empty())
            continue;
        ArmySnapshot::Unit ready;
        ready.row = unit;
        ready.martial = battle::commander_martial(world, unit.commander);
        ready.can_deploy = facts.answer_call &&
                           (facts.owner.kind != OwnerKind::Crown || unit.tag == ArmyTag::Regular) &&
                           check_front_assignment(world, rules, actor, {unit.id, kNorthFront}).empty();
        ready.can_disband =
            unit.tag == ArmyTag::Levy &&
            check_disband(world, rules, actor, {unit.id, cmd::ArmyDisbandReason::Owner}).empty();
        facts.units.push_back(ready);
    }
}

// One route query for a given province and regiment. Reserve the actual march stock for
// field combat; the forecast for the following supply day uses that same incoming stock.
void available_routes(ArmySnapshot& facts, const World& world, const ArmyRules& rules, const Routes& routes) {
    ProvinceId previous;
    for (const auto& threat : facts.threats) {
        const auto target = threat.province;
        if (previous == target || threat.covered || !threat.relevant)
            continue;
        previous = target;
        for (const auto& unit : facts.units) {
            const auto& row = unit.row;
            if (target == row.province &&
                (!threat.fort ||
                 !check_siege(world, facts.owner.dynasty, {row.id, target, 1}, &rules).empty()))
                continue;
            const auto march = march_forecast(world, rules, routes, row, target, facts.departure);
            if (!march || row.expired(facts.departure + march->days))
                continue;
            auto incoming = row;
            incoming.supply_x100 = march->supply_x100;
            const auto pool = arrival_supply(world, rules, routes, incoming, target);
            facts.approaches.push_back({row.id, target, *march, {pool, supply_step(rules, pool, incoming)}});
        }
    }
}

// A background dynasty has only its existing troops. An E17 planner may also present
// the existing levy order to its spending and urgency filters. No automatic purchase here.
std::optional<cmd::RaiseArmy> reserve(const ArmySnapshot& facts,
                                      const World& world,
                                      const CommandContent& content,
                                      const ArmyRules& rules) {
    const auto at = std::ranges::find_if(
        facts.threats, [](const auto& objective) { return objective.relevant && !objective.covered; });
    if (at == facts.threats.end()) {
        if (facts.owner.kind == OwnerKind::Crown && facts.answer_call && facts.threats.empty() &&
            std::ranges::none_of(facts.units, [](const auto& unit) { return unit.can_deploy; }))
            return advisor::crown_front_replacement(world, content);
        return std::nullopt;
    }
    if (facts.owner.kind == OwnerKind::Crown) {
        if (!world.manpower(facts.owner))
            return std::nullopt;
        // A lawful route for the existing force does not imply a route for new recruits.
        // Price reinforcement only where the actual dispatch has left a gap.
        const auto dispatch = propose_army_commands(facts, rules);
        ProvinceId considered;
        for (const auto& threat : facts.threats) {
            if (!threat.relevant || threat.covered || threat.province == considered)
                continue;
            considered = threat.province;
            const auto sent = std::ranges::any_of(dispatch, [&](const Command& order) {
                if (const auto* move = std::get_if<cmd::OrderMove>(&order.payload))
                    return move->target == threat.province;
                const auto* siege = std::get_if<cmd::OrderSiege>(&order.payload);
                return siege && siege->province == threat.province;
            });
            if (!sent) {
                const auto help = advisor::crown_reinforcement(world, content, threat.province);
                if (help)
                    return help;
            }
        }
        return std::nullopt;
    }
    const auto actor = facts.owner.dynasty;
    if (!is_ai_managed(world, actor) || std::ranges::any_of(world.army().armies, [&](const Army& unit) {
            return unit.side() == facts.owner && unit.tag == ArmyTag::Levy;
        }))
        return std::nullopt;
    cmd::RaiseArmy order;
    order.dynasty = actor;
    order.tag = ArmyTag::Levy;
    if (!check_raise(world, rules, content.court, actor, order).empty())
        return std::nullopt;
    return order;
}
}  // namespace

ArmySnapshot army_snapshot(const World& world,
                           const CommandContent& content,
                           Owner owner,
                           std::span<const Command> pending) {
    ArmySnapshot facts;
    if (!world.army_enabled() || !world.economy_present() || !world.dynasty_mode() || !content.army_routes ||
        !is_sane_date(world.today() + 1) ||
        !((owner.kind == OwnerKind::Crown && !owner.dynasty.valid()) ||
          (owner.kind == OwnerKind::Dynasty && world.exists(owner.dynasty))))
        return facts;
    const auto& rules = rules_or_defaults(content.army);
    facts.owner = owner;
    facts.departure = world.today() + 1;
    const auto queued = commitments(world, owner, pending);
    visible_sites(facts, world, *content.army_routes, queued);
    available_assaults(facts, world, rules, *content.army_routes, queued);
    facts.answer_call = owner.kind == OwnerKind::Crown ? crown_needs_contingent(world, rules, pending)
                                                       : requested(world, rules, facts) && !queued.deployed;
    available_units(facts, world, rules, queued);
    available_routes(facts, world, rules, *content.army_routes);
    if (!queued.mustering)
        facts.muster = reserve(facts, world, content, rules);
    return facts;
}
}  // namespace pat::sim::army
