#include "pat/game/army_map_view.hpp"

#include "pat/game/world_view.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/supply.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <utility>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;

ui::MilitaryMapSide side(OwnerKind kind) {
    if (kind == OwnerKind::Crown)
        return ui::MilitaryMapSide::Crown;
    return kind == OwnerKind::Rebels ? ui::MilitaryMapSide::Rebels : ui::MilitaryMapSide::House;
}

std::vector<ProvinceId>
binding(const ArmyContext& context, std::size_t count, std::span<const ProvinceId> map_to_world) {
    std::vector<ProvinceId> result(count + 1);
    for (std::size_t map = 1; map <= count; ++map) {
        if (map_to_world.empty()) {
            if (map <= context.world.provinces().size())
                result[map] = ProvinceId(static_cast<std::uint32_t>(map - 1));
        } else if (map < map_to_world.size() && context.world.exists(map_to_world[map])) {
            result[map] = map_to_world[map];
        }
    }
    return result;
}

std::uint32_t map_id(std::span<const ProvinceId> provinces, ProvinceId id) {
    if (!id.valid())
        return 0;
    const auto at = std::find(provinces.begin() + 1, provinces.end(), id);
    return at == provinces.end() ? 0 : static_cast<std::uint32_t>(at - provinces.begin());
}

std::optional<ui::ArmyMapSupplyView> supply(const ArmyContext& context, ProvinceId province) {
    const auto& world = context.world;
    const auto& rules = military_rules(context);
    if (!visible_army_supply(context, province))
        return std::nullopt;
    economy::Breakdown tree;
    const auto pool = province_supply(world, rules, *context.rules.army_routes, province, &tree);
    return ui::ArmyMapSupplyView{pool.limit,
                                 pool.need,
                                 pool.cover_pm,
                                 context.loc.format("ui.army.map.supply_scope"),
                                 army_explanation(context, tree)};
}
}  // namespace

ui::MapMarkersView build_map_markers_view(const ArmyContext& context,
                                          std::size_t map_province_count,
                                          std::span<const sim::ProvinceId> map_to_world) {
    ui::MapMarkersView view;
    if (!army_available(context) || map_province_count > std::numeric_limits<std::uint32_t>::max())
        return view;
    view.available = true;
    view.title = context.loc.format("ui.army.map.title");
    view.supply_label = context.loc.format("ui.army.map.supply");
    view.fortification_label = context.loc.format("ui.army.map.fortifications");
    view.unrest_label = context.loc.format("ui.army.map.unrest");
    const auto provinces = binding(context, map_province_count, map_to_world);
    std::vector<const Army*> visible;
    for (const auto& unit : context.world.army().armies) {
        if (const auto* known = visible_army(context, unit.id))
            visible.push_back(known);
    }
    for (const auto* unit : visible) {
        if (unit->pos_kind != PosKind::InProvince && unit->pos_kind != PosKind::OnEdge)
            continue;
        const auto map = map_id(provinces, unit->province);
        if (!map)
            continue;
        const auto label = army_owner(context, unit->side());
        const bool marching = unit->pos_kind == PosKind::OnEdge;
        auto stack = std::ranges::find_if(view.stacks, [&](const auto& row) {
            return row.map_province == map && row.side == side(unit->owner_kind) &&
                   row.owner_id == unit->owner.value() && row.marching == marching &&
                   row.own == army_belongs_to_viewer(context, *unit);
        });
        if (stack == view.stacks.end()) {
            ui::ArmyMapStackView row;
            row.map_province = map;
            row.side = side(unit->owner_kind);
            row.owner_id = unit->owner.value();
            row.owner = label;
            row.own = army_belongs_to_viewer(context, *unit);
            row.marching = marching;
            view.stacks.push_back(std::move(row));
            stack = view.stacks.end() - 1;
        }
        stack->armies.push_back(unit->id);
        stack->people += unit->size();
        for (std::size_t k = 0; k < kBranchCount; ++k)
            stack->composition[k] += unit->comp[k];
        if (!army_belongs_to_viewer(context, *unit))
            continue;
        ui::ArmyMapRouteView route;
        route.army = unit->id;
        route.marching = marching;
        route.map_provinces.push_back(map);
        const auto append = [&](ProvinceId next) {
            const auto mapped = map_id(provinces, next);
            if (!mapped)
                return false;
            if (route.map_provinces.back() != mapped)
                route.map_provinces.push_back(mapped);
            return true;
        };
        bool mapped = true;
        if (marching) {
            mapped = append(unit->to);
            route.arrival = format_date(context.loc, unit->arrive_on);
        }
        if (const auto* orders = context.world.find_army_orders(unit->id); orders && mapped) {
            for (std::size_t i = orders->path_pos; i < orders->path_len; ++i) {
                if (!append(ProvinceId(orders->path[i])))
                    break;  // A missing binding must never create a false jump over a province.
            }
        }
        if (route.map_provinces.size() > 1)
            view.routes.push_back(std::move(route));
    }
    std::ranges::sort(view.stacks, {}, [](const auto& row) {
        return std::tuple{row.map_province, row.side, row.owner_id, row.marching, row.own};
    });
    for (std::size_t map = 1; map < provinces.size(); ++map) {
        const auto province = provinces[map];
        if (!province.valid() || !visible_military_province(context, province))
            continue;
        ui::MilitaryMapProvinceView row;
        row.map_province = static_cast<std::uint32_t>(map);
        row.name = army_province(context, province);
        if (context.world.economy_present()) {
            const auto unrest = context.world.economy().provinces.unrest[province.index()].raw();
            row.unrest_x100 =
                static_cast<std::int32_t>(std::int64_t{unrest} * 100 / core::Fixed32::from_int(1).raw());
            if (context.rules.army_routes && context.rules.army_routes->terrain(province) != Terrain{})
                row.supply = supply(context, province);
        }
        if (const auto* fort = context.world.find_fortress(province); fort && !fort->cooldown_only())
            row.fortress = ui::ArmyMapFortressView{
                fort->level, fort->wall_pm, fort->garrison, fort->holder == FortHolder::Rebels};
        if (const auto* siege = context.world.find_siege_at(province))
            row.siege = ui::ArmyMapSiegeView{
                siege->id,
                siege->progress_pm,
                siege->stage == SiegeStage::Breached ||
                    (row.fortress && row.fortress->wall_pm <= military_rules(context).siege_breach_wall),
                siege->stage == SiegeStage::Starving,
                army_owner(context, siege->side())};
        view.provinces.push_back(std::move(row));
    }
    return view;
}
}  // namespace pat::game
