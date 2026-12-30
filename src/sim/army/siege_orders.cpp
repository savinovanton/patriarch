#include "pat/core/assert.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/world.hpp"

#include <span>

#include "../sorted_rows.hpp"
#include "assault_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;

// Scripted edits preserve cooldowns and cannot use a garrison write to bypass a fortress's capacity.
// A newly created fortress starts with the capacity stated by the scenario.
D edit_fortress(const World& world, DynastyId actor, const cmd::SetFortress& edit, Fortress& row) {
    if (actor.valid())
        return D::NotSystem;
    if (!world.army_enabled())
        return D::ArmyOff;
    if (!world.exists(edit.province))
        return D::UnknownProvince;
    if (!edit.mask || (edit.mask & ~cmd::kFortAll) != 0)
        return D::BadArgument;
    if (const auto* old = world.find_fortress(edit.province)) {
        row = *old;
        if (old->cooldown_only() && (edit.mask & cmd::kFortGarrison))
            row.garrison_max = edit.garrison;
    } else {
        if (!world.can_reserve_fortresses(std::span(&edit.province, 1)))
            return D::TableFull;
        row.province = edit.province;
        if (edit.mask & cmd::kFortGarrison)
            row.garrison_max = edit.garrison;
    }
    if (edit.mask & cmd::kFortLevel)
        row.level = edit.level;
    if (edit.mask & cmd::kFortHolder)
        row.holder = edit.holder;
    if (edit.mask & cmd::kFortGarrison)
        row.garrison = edit.garrison;
    if (edit.mask & cmd::kFortStores)
        row.stores_days = edit.stores_days;
    if (edit.mask & cmd::kFortWalls)
        row.wall_pm = edit.wall_pm;
    if (row.level > kMaxFortressLevel || row.garrison > row.garrison_max || row.wall_pm > kMaxWallPm ||
        (row.holder != FortHolder::Rebels && row.holder != FortHolder::Owner))
        return D::BadArgument;
    if (row.holder != FortHolder::Rebels && world.find_siege_at(row.province))
        return D::SiegeExists;
    return D::None;
}
}  // namespace

Denials
check_siege(const World& world, DynastyId actor, const cmd::OrderSiege& order, const ArmyRules* configured) {
    const bool is_assault = order.mode == 2;
    if (order.mode != 1 && !is_assault)
        return {{D::BadArgument}};
    auto errors = movement::check_actor(world, actor, order.army, is_assault);
    if (!errors.empty())
        return errors;
    const auto& unit = *world.find_army(order.army);
    if (unit.owner_kind == OwnerKind::Rebels)
        return {{D::RebelsNotOrderable}};
    if (!world.exists(order.province))
        return {{D::UnknownProvince, order.province.value()}};
    const auto* orders = world.find_army_orders(order.army);
    if (unit.pos_kind != PosKind::InProvince || (orders && !is_assault) || unit.expired(world.today()))
        return {{D::NotIdle}};
    if (unit.province != order.province)
        return {{D::DifferentProvince}};
    const auto* fort = world.find_fortress(order.province);
    if (!fort || fort->holder != FortHolder::Rebels)
        return {{D::NoHostileFortress}};
    const auto* siege = world.find_siege_at(order.province);
    if (siege && siege->side() != unit.side())
        return {{D::SiegeExists}};
    if (is_assault) {
        const auto& rules = rules_or_defaults(configured);
        if (!siege)
            return {{D::AssaultNotReady, 0, rules.siege_assault_min_progress}};
        if (!assault::investing(*siege, unit.id, orders))
            return {{D::NotIdle}};
        if (!assault::ready(*siege, *fort, rules, world.today()))
            return {{D::AssaultNotReady, siege->progress_pm, rules.siege_assault_min_progress}};
    } else if (siege) {
        if (siege->assault_ordered == assault::kOrdered)
            return {{D::SiegeExists}};
    } else if (world.army().sieges.size() >= kMaxSieges ||
               world.army().meta.next_siege_id == detail::kMaxCounter) {
        return {{D::TableFull}};
    }
    return {};
}

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::OrderSiege& order,
                                                  const CommandContent& content) {
    return verdict(check_siege(world, actor, order, content.army));
}
Siege opening_siege(const Army& lead, ProvinceId province, Date date) {
    Siege first;
    first.province = province;
    first.besieger_kind = lead.owner_kind;
    first.besieger = lead.owner;
    first.lead_army = lead.id;
    first.started = date;
    return first;
}

void apply_command(World& world, const cmd::OrderSiege& order, const CommandContent&) {
    const auto& unit = *world.find_army(order.army);
    if (order.mode == 2) {
        auto siege = *world.find_siege_at(order.province);
        siege.assault_ordered = assault::kOrdered;
        PAT_VERIFY(world.update_siege(siege));
        return;
    }
    if (!world.find_siege_at(order.province)) {
        PAT_VERIFY(world.add_siege(opening_siege(unit, order.province, world.today())).has_value());
    }
    Orders orders;
    orders.army = unit.id;
    orders.count = 1;
    orders.items[0] = {OrderKind::Siege, order.province};
    PAT_VERIFY(world.set_army_orders(orders));
}

core::Result<void, CommandError>
validate_command(const World& world, DynastyId actor, const cmd::SetFortress& edit, const CommandContent&) {
    Fortress row;
    const auto denial = edit_fortress(world, actor, edit, row);
    if (denial != D::None)
        return verdict({{denial}});
    return core::Result<void, CommandError>::ok();
}
void apply_command(World& world, const cmd::SetFortress& edit, const CommandContent&) {
    Fortress row;
    PAT_VERIFY(edit_fortress(world, {}, edit, row) == D::None);
    PAT_VERIFY(world.set_fortress(row));
}
}  // namespace pat::sim::army
