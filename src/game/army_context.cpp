#include "pat/game/army_context.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <string_view>

namespace pat::game {
namespace {
const sim::army::ProvinceGraph* graph(const ArmyContext& ctx) {
    return ctx.rules.army_routes ? &ctx.rules.army_routes->graph() : nullptr;
}
}  // namespace

bool army_available(const ArmyContext& ctx) {
    if (!ctx.world.dynasty_mode() || !ctx.world.army_enabled() || !ctx.world.exists(ctx.viewer))
        return false;
    const auto player = sim::game::player_dynasty(ctx.world);
    return !player.valid() || ctx.viewer == player;
}

bool visible_military_province(const ArmyContext& ctx, sim::ProvinceId province) {
    return army_available(ctx) &&
           sim::army_province_visible(
               ctx.world, {sim::army::OwnerKind::Dynasty, ctx.viewer}, province, graph(ctx));
}

const sim::army::Army* visible_army(const ArmyContext& ctx, sim::army::ArmyId id) {
    if (!army_available(ctx))
        return nullptr;
    const auto* row = ctx.world.find_army(id);
    return row && sim::army_visible(ctx.world, ctx.viewer, *row, graph(ctx)) ? row : nullptr;
}

bool army_belongs_to_viewer(const ArmyContext& ctx, const sim::army::Army& unit) {
    return unit.owner_kind == sim::army::OwnerKind::Dynasty && unit.owner == ctx.viewer;
}

const sim::army::Army* own_army(const ArmyContext& ctx, sim::army::ArmyId id) {
    const auto* unit = visible_army(ctx, id);
    return unit && army_belongs_to_viewer(ctx, *unit) ? unit : nullptr;
}

bool visible_army_supply(const ArmyContext& ctx, sim::ProvinceId province) {
    return visible_military_province(ctx, province) &&
           std::ranges::all_of(ctx.world.armies_in(province),
                               [&](const auto id) { return visible_army(ctx, id) != nullptr; });
}

bool visible_battle(const ArmyContext& ctx, const sim::army::BattleReport& report) {
    if (!army_available(ctx))
        return false;
    return std::ranges::any_of(report.sides,
                               [&](const auto& side) {
                                   return side.owner_kind == sim::army::OwnerKind::Dynasty &&
                                          side.owner == ctx.viewer;
                               }) ||
           visible_military_province(ctx, report.province);
}

const sim::army::ArmyRules& military_rules(const ArmyContext& ctx) {
    return sim::army::rules_or_defaults(ctx.rules.army);
}

std::string army_person(const ArmyContext& ctx, sim::CharacterId person) {
    return ctx.world.exists(person) ? character_display_name(ctx.world, person, ctx.names.names)
                                    : ctx.loc.format("ui.army.view.vacant");
}

std::string army_province(const ArmyContext& ctx, sim::ProvinceId province) {
    if (!ctx.world.exists(province))
        return {};
    return ctx.province_name ? ctx.province_name(province)
                             : ctx.loc.format("ui.province.name", {loc::Arg("id", province.index() + 1)});
}

std::string army_owner(const ArmyContext& ctx, sim::army::Owner owner) {
    using Kind = sim::army::OwnerKind;
    if (owner.kind == Kind::Crown)
        return ctx.loc.format("ui.province_window.view.owner.crown");
    if (owner.kind == Kind::Rebels)
        return ctx.loc.format("army.tag.insurgents");
    if (owner.kind != Kind::Dynasty || !ctx.world.exists(owner.dynasty))
        return {};
    return campaign_house_display_name(ctx.loc, ctx.world, owner.dynasty, ctx.names);
}

std::string army_denial(const ArmyContext& ctx, const sim::army::Denials& source) {
    std::string result;
    for (const auto& reason : source) {
        const auto key = reason.code == sim::army::ArmyDenial::CannotAfford
                             ? std::string_view{"court.denial.cannot_afford"}
                             : sim::army::denial_key(static_cast<std::uint8_t>(reason.code));
        if (!result.empty())
            result += " ";
        result += ctx.loc.format(key.empty() ? std::string_view{"army.denial.bad_argument"} : key);
    }
    return result;
}

ui::Explanation army_explanation(const ArmyContext& ctx, const sim::economy::Breakdown& tree) {
    if (tree.empty())
        return {};
    return breakdown_explanation(ctx.loc, tree);
}
}  // namespace pat::game
