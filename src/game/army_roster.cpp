#include "pat/game/army_roster.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/economy/money.hpp"

#include <algorithm>
#include <utility>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;
using Page = ui::ArmyRosterPage;
using Action = ui::ArmyRosterAction;
using loc::Arg;

std::string status(const ui::RegimentRow& row) {
    std::string text;
    for (const auto& warning : row.warnings) {
        if (!text.empty())
            text += " ";
        text += warning;
    }
    return text;
}

std::string numbers(const ArmyContext& ctx, const ui::RegimentRow& row) {
    return ctx.loc.format("ui.army.roster.figures",
                          {Arg("people", row.strength),
                           Arg("morale", format_decimal(ctx.loc, row.morale_x100, 2)),
                           Arg("supply", format_decimal(ctx.loc, row.supply_x100, 2))});
}

void inspect(const ArmyContext& ctx, const ui::ArmyView& detail, ui::ArmyRosterView& page) {
    const auto& row = detail.row;
    auto& loc = ctx.loc;
    page.selection = row.id;
    page.title = row.title;
    page.subtitle = row.location + " · " + row.orders;
    page.stat_label = loc.format("ui.army.roster.headcount");
    page.stat = format_decimal(loc, static_cast<std::int64_t>(row.strength), 0);
    page.primary = loc.format("ui.army.roster.composition");
    page.secondary = loc.format("ui.army.roster.command");
    page.entries.push_back({loc.format("army.term.composition"), detail.panel.composition});
    page.entries.push_back(
        {loc.format("army.term.quality"),
         loc.format("ui.army.roster.trained",
                    {Arg("quality", detail.quality), Arg("experience", detail.experience)})});
    page.entries.push_back(
        {loc.format("army.term.upkeep"),
         loc.format("ui.army.roster.per_month", {Arg("amount", format_money(loc, detail.upkeep_kop))}),
         {},
         detail.upkeep});
    page.info[0] = {loc.format("ui.army.commander"), row.commander, {Action::Commander, row.id}};
    page.info[1] = {loc.format("army.term.supply"),
                    numbers(ctx, row),
                    {},
                    detail.supply ? detail.supply->capacity : ui::Explanation{}};
    if (detail.siege) {
        const auto& siege = *detail.siege;
        page.info[2] = {loc.format("ui.army.siege"),
                        siege.stage + " · " +
                            format_breakdown_value(loc, economy::Unit::Permille, siege.progress_pm, false),
                        {Action::Siege, siege.id},
                        siege.progress};
    } else {
        const auto forecast = detail.supply ? &*detail.supply : nullptr;
        page.info[2] = {loc.format("ui.army.roster.orders"),
                        row.orders,
                        {Action::Orders, row.id},
                        forecast ? forecast->attrition : ui::Explanation{}};
    }
    page.status = status(row);
    page.actions = {{{Action::Orders, row.id},
                     {Action::Commander, row.id},
                     {Action::Map, row.id},
                     {Action::Front, row.id},
                     detail.siege ? ui::ArmyRosterRequest{Action::Siege, detail.siege->id}
                                  : ui::ArmyRosterRequest{Action::Reports, 0},
                     {Action::List, row.id}}};
}

void reports(const ArmyContext& ctx, ui::ArmyRosterView& page) {
    const auto& loc = ctx.loc;
    page.title = loc.format("ui.army.roster.reports");
    page.primary = loc.format("ui.army.battle_report");
    page.secondary = loc.format("ui.army.roster.sieges");
    page.empty = loc.format("ui.army.roster.no_reports");
    const auto& history = ctx.world.army().battle_log;
    for (auto it = history.rbegin(); it != history.rend(); ++it) {
        if (!visible_battle(ctx, *it))
            continue;
        const auto& winner = it->sides[it->winner_side];
        auto& line = page.entries.emplace_back();
        line.title = loc.format(
            "ui.army.view.battle",
            {Arg("place", army_province(ctx, it->province)), Arg("date", format_date(loc, it->date))});
        line.detail = loc.format("ui.army.roster.victor",
                                 {Arg("side", army_owner(ctx, {winner.owner_kind, winner.owner}))});
        line.link = {Action::Report, it->seq};
    }
    page.stat_label = page.primary;
    page.stat = format_decimal(loc, static_cast<std::int64_t>(page.entries.size()), 0);
    // Keep every visible siege reachable, even when the attacking regiment disbands.
    for (const auto& item : ctx.world.army().sieges) {
        const auto siege = build_siege_view(ctx, item.id);
        if (!siege)
            continue;
        auto& entry = page.secondary_entries.emplace_back();
        entry.title = siege->place;
        entry.detail = siege->stage + " · " +
                       format_breakdown_value(loc, economy::Unit::Permille, siege->progress_pm, false);
        entry.explanation = siege->progress;
        entry.link = {Action::Siege, siege->id};
    }
    if (page.secondary_entries.empty())
        page.info[0] = {loc.format("ui.army.roster.no_sieges"), {}};
    page.actions = {{{Action::List, 0}, {Action::Map, 0}, {Action::Front, 0}}};
}
}  // namespace

std::optional<ui::ArmyRosterView>
build_army_roster(const ArmyContext& ctx, ui::ArmyRosterPage which, ArmyId selected) {
    if (!army_available(ctx))
        return std::nullopt;
    const auto& loc = ctx.loc;
    ui::ArmyRosterView page;
    page.page = which;
    page.subtitle =
        army_owner(ctx, {OwnerKind::Dynasty, ctx.viewer}) + " · " + format_date(loc, ctx.world.today());
    if (which == Page::Inspector) {
        const auto detail = build_army_view(ctx, selected);
        if (!detail)
            return std::nullopt;
        inspect(ctx, *detail, page);
    } else if (which == Page::Reports) {
        reports(ctx, page);
    } else {
        auto list = build_army_list_view(ctx);
        page.title = loc.format("ui.army.roster.title");
        page.stat_label = loc.format("ui.army.roster.count");
        page.stat =
            loc.format("ui.army.roster.limit",
                       {Arg("n", list.units.size()), Arg("limit", military_rules(ctx).limits_dynasty)});
        page.primary = loc.format("ui.army.roster.banners");
        page.secondary = loc.format("ui.army.roster.resources");
        page.empty = loc.format("ui.army.roster.empty");
        if (!list.units.empty()) {
            page.selection = std::ranges::find(list.units, selected, &ui::RegimentRow::id) == list.units.end()
                                 ? list.units.front().id
                                 : selected;
            page.actions[0] = {Action::Inspect, page.selection};
        }
        for (const auto& row : list.units) {
            page.entries.push_back(
                {row.title + " · " + row.location, numbers(ctx, row), {Action::Inspect, row.id}});
            if (row.id == page.selection)
                page.status = status(row);
        }
        page.info[0] = {loc.format("ui.army.roster.reserve"),
                        loc.format("ui.army.roster.strength",
                                   {Arg("n", ctx.world.manpower({OwnerKind::Dynasty, ctx.viewer})),
                                    Arg("count", list.troops)})};
        page.info[1] = {loc.format("ui.army.roster.treasury"),
                        format_money(loc, ctx.world.treasury(economy::AccountRef::of(ctx.viewer)))};
        page.info[2] = {
            loc.format("army.term.upkeep"),
            loc.format("ui.army.roster.per_month", {Arg("amount", format_money(loc, list.upkeep_kop))})};
        page.actions[1] = {Action::Muster, 0};
        page.actions[2] = {Action::Levy, 0};
        page.actions[3] = {Action::Front, page.selection};
        page.actions[4] = {Action::Map, 0};
        page.actions[5] = {Action::Reports, 0};
    }
    if (!ctx.world.find_front(kNorthFront)) {
        for (auto& action : page.actions)
            if (action.action == Action::Front)
                action = {};
    }
    return page;
}

std::optional<Command> army_assault_order(const ArmyContext& ctx, SiegeId id) {
    if (!army_available(ctx))
        return std::nullopt;
    const auto* siege = ctx.world.find_siege(id);
    if (!siege || !own_army(ctx, siege->lead_army))
        return std::nullopt;
    const cmd::OrderSiege order{siege->lead_army, siege->province, 2};
    if (!check_siege(ctx.world, ctx.viewer, order, &military_rules(ctx)).empty())
        return std::nullopt;
    return Command{ctx.viewer, order};
}

std::optional<Command> army_front_order(const ArmyContext& ctx, ArmyId id, bool recall) {
    if (!own_army(ctx, id))
        return std::nullopt;
    const auto& rules = military_rules(ctx);
    if (recall) {
        const cmd::RecallFromFront order{id, cmd::FrontRecall::Owner};
        if (check_front_recall(ctx.world, rules, ctx.viewer, order).empty())
            return Command{ctx.viewer, order};
    } else {
        const cmd::AssignToFront order{id, kNorthFront};
        if (check_front_assignment(ctx.world, rules, ctx.viewer, order).empty())
            return Command{ctx.viewer, order};
    }
    return std::nullopt;
}

}  // namespace pat::game
