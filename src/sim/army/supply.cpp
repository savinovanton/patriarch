#include "pat/sim/army/supply.hpp"

#include "pat/sim/army/routes.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "battle_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
namespace {
using Position = std::pair<ProvinceId, ArmyId>;
using Group = economy::Group;

// Supply is queued after all battles but applied at the same boundary. Only participants
// need a projected row. Marching and dispersed units no longer draw from the province.
std::vector<Army>
battle_changes(const World& world, const ArmyRules& rules, std::span<const Command> orders) {
    std::vector<Army> changed;
    if (world.army_index().contested.empty())
        return changed;
    for (const auto& order : orders) {
        const auto* receipt = std::get_if<cmd::ResolveBattle>(&order.payload);
        if (!receipt || !receipt->report)
            continue;
        const auto& report = *receipt->report;
        for (std::size_t i = 0; i < report.sides.size(); ++i) {
            const auto id = report.sides[i].army;
            auto at = std::ranges::lower_bound(changed, id, {}, &Army::id);
            if (at == changed.end() || at->id != id) {
                const auto* current = world.find_army(id);
                if (!current)
                    continue;
                at = changed.insert(at, *current);
            }
            *at = battle::aftermath(rules, *at, report, i);
        }
    }
    return changed;
}

const Army& provisioned_row(const World& world, ArmyId id, std::span<const Army> changed) {
    if (!changed.empty()) {
        const auto at = std::ranges::lower_bound(changed, id, {}, &Army::id);
        if (at != changed.end() && at->id == id)
            return *at;
    }
    return *world.find_army(id);
}

std::int32_t
access(const World& world, const ArmyRules& rules, const Army& unit, ProvinceId province, bool rebel_fort) {
    if (unit.owner_kind == OwnerKind::Rebels)
        return province == unit.home ? rules.supply_rebels_home_pm : rules.supply_hostile_pm;
    if (rebel_fort)
        return rules.supply_hostile_pm;
    const auto index = province.index();
    const auto kind = static_cast<economy::OwnerKind>(world.economy().provinces.owner_kind[index]);
    if (kind == economy::OwnerKind::Crown ||
        (kind == economy::OwnerKind::Dynasty && unit.owner == world.provinces().owner[index]))
        return rules.supply_own_pm;
    // The friendship modifier is reserved for E15. Passage alone does not grant supply.
    return rules.supply_foreign_pm;
}

std::span<const Position> stationed_at(const World& world, ProvinceId province) {
    const auto& index = world.army_index().by_province;
    return std::ranges::equal_range(index, province, {}, &Position::first);
}

SupplyPool allocation(const World& world,
                      const ArmyRules& rules,
                      const Routes& routes,
                      ProvinceId province,
                      std::span<const Position> positions,
                      economy::Breakdown* limit,
                      economy::Breakdown* attrition,
                      const Army* incoming = nullptr,
                      std::span<const Army> changed = {}) {
    if (!world.economy_present() || !world.exists(province) || routes.terrain(province) == Terrain{})
        return {};
    const auto* fort = world.find_fortress(province);
    const bool rebel_fort = fort && fort->holder == FortHolder::Rebels;
    const auto population = [&](Group group) {
        return world.economy().groups.size[economy::group_row(province.index(), group)];
    };
    std::int64_t need = 0;
    std::int64_t weighted_access = 0;
    const auto include = [&](const Army& unit) {
        if (unit.expired(world.today()))
            return;
        const auto ration = supply_need(rules, unit.comp);
        need += ration;
        weighted_access += ration * access(world, rules, unit, province, rebel_fort);
    };
    for (const auto& entry : positions) {
        const auto& unit = provisioned_row(world, entry.second, changed);
        if (unit.pos_kind == PosKind::InProvince)
            include(unit);
    }
    if (incoming && !(incoming->pos_kind == PosKind::InProvince && incoming->province == province))
        include(*incoming);
    const auto relation_pm = need ? static_cast<std::int32_t>(weighted_access / need) : rules.supply_own_pm;
    const SupplySource source{population(Group::Peasants),
                              population(Group::Townsfolk),
                              population(Group::Cossacks),
                              routes.terrain(province),
                              relation_pm,
                              0};
    return province_supply(rules, source, world.today(), need, limit, attrition);
}

class SupplySystem final : public System {
public:
    std::string_view name() const override { return "army.supply"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.economy_present() || !tick.content || !tick.content->army_routes)
            return;
        const auto& routes = *tick.content->army_routes;
        const auto& rules = movement::rules_of(*tick.content);
        (void)queue_supply(world, rules, routes, tick.emitted);
    }
};
}  // namespace

std::size_t
queue_supply(const World& world, const ArmyRules& rules, const Routes& routes, std::vector<Command>& orders) {
    const auto changed = battle_changes(world, rules, orders);
    std::size_t visited = 0;
    std::span<const Position> remaining = world.army_index().by_province;
    while (!remaining.empty()) {
        const auto province = remaining.front().first;
        std::size_t count = 1;
        while (count < remaining.size() && remaining[count].first == province)
            ++count;
        ++visited;
        const auto positions = remaining.first(count);
        remaining = remaining.subspan(count);
        const auto pool =
            allocation(world, rules, routes, province, positions, nullptr, nullptr, nullptr, changed);
        if (!pool.need)
            continue;
        // Allocate once, even if the province holds more than one wire batch.
        cmd::ApplyArmyAttrition batch{province, cmd::AttritionReason::Supply, {}};
        for (const auto& entry : positions) {
            const auto& unit = provisioned_row(world, entry.second, changed);
            if (unit.pos_kind != PosKind::InProvince || unit.expired(world.today()))
                continue;
            const auto after = supply_step(rules, pool, unit);
            if (after.supply_x100 == unit.supply_x100 && after.morale_x100 == unit.morale_x100 &&
                army_size(after.losses) == 0)
                continue;
            if (batch.entries.empty())
                batch.entries.reserve(std::min(count, cmd::kMaxAttritionEntries));
            batch.entries.push_back({unit.id,
                                     after.losses,
                                     after.morale_x100 - unit.morale_x100,
                                     after.supply_x100,
                                     0,
                                     0,
                                     unit.pay_arrears_months});
            if (batch.entries.size() == cmd::kMaxAttritionEntries) {
                orders.push_back({{}, std::move(batch)});
                batch = {province, cmd::AttritionReason::Supply, {}};
            }
        }
        if (!batch.entries.empty())
            orders.push_back({{}, std::move(batch)});
    }
    return visited;
}

SupplyPool province_supply(const World& world,
                           const ArmyRules& rules,
                           const Routes& routes,
                           ProvinceId province,
                           economy::Breakdown* limit,
                           economy::Breakdown* attrition) {
    return allocation(world, rules, routes, province, stationed_at(world, province), limit, attrition);
}

SupplyPool arrival_supply(const World& world,
                          const ArmyRules& rules,
                          const Routes& routes,
                          const Army& unit,
                          ProvinceId province,
                          economy::Breakdown* limit,
                          economy::Breakdown* attrition) {
    return allocation(world, rules, routes, province, stationed_at(world, province), limit, attrition, &unit);
}

std::optional<SupplyForecast> supply_forecast(const World& world,
                                              const ArmyRules& rules,
                                              const Routes& routes,
                                              ArmyId id,
                                              ProvinceId province,
                                              economy::Breakdown* limit,
                                              economy::Breakdown* attrition) {
    const auto* unit = world.find_army(id);
    if (!unit || unit->expired(world.today()))
        return std::nullopt;
    const auto pool = arrival_supply(world, rules, routes, *unit, province, limit, attrition);
    if (!pool.need)
        return std::nullopt;
    return SupplyForecast{pool, supply_step(rules, pool, *unit)};
}

void install_army_supply_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<SupplySystem>());
}
}  // namespace pat::sim::army
