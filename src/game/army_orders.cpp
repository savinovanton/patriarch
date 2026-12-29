#include "army_orders.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/sim/army/front.hpp"
#include "pat/sim/army/siege.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;
using Kind = ui::ArmyOrderKind;

struct OrderChoice {
    ui::ArmyOrderPreview preview;
    std::optional<Command> command;
};

struct OrderChoices {
    std::vector<OrderChoice> choices;
    std::vector<ui::ArmyMoveView> destinations;
    std::string front_denial;
};

std::string troops(const ArmyContext& ctx, std::uint64_t size) {
    return ctx.loc.format("ui.army.order.troops", {loc::Arg("n", size)});
}

std::string regiment(const ArmyContext& ctx, ArmyId id) {
    return ctx.loc.format("ui.army.order.regiment", {loc::Arg("id", id)});
}

ui::ArmyOrderPreview
preview(const ArmyContext& ctx, Kind kind, std::string target, std::string_view explanation) {
    ui::ArmyOrderPreview result;
    result.kind = kind;
    result.target = std::move(target);
    result.explanation = ctx.loc.format(explanation);
    return result;
}

void add(const ArmyContext& ctx,
         OrderChoices& out,
         ui::ArmyOrderPreview item,
         Command command,
         const Denials& reasons) {
    item.denial = army_denial(ctx, reasons);
    out.choices.push_back(
        {std::move(item), reasons.empty() ? std::optional{std::move(command)} : std::nullopt});
}

void unavailable(const ArmyContext& ctx, OrderChoices& out, Kind kind, std::string_view key) {
    auto item = preview(ctx, kind, {}, key);
    item.denial = item.explanation;
    out.choices.push_back({std::move(item), std::nullopt});
}

OrderChoices orders(const ArmyContext& ctx, ArmyId id, const ArmySelection& selection) {
    OrderChoices out;
    const auto* unit = own_army(ctx, id);
    if (!unit)
        return out;
    const auto& rules = military_rules(ctx);
    const auto key = std::to_string(id);

    for (const auto target : selection.destinations) {
        if (std::ranges::any_of(out.destinations, [&](const auto& v) { return v.target == target.value(); }))
            continue;
        auto move = build_army_move_view(ctx, id, target);
        if (!move)
            continue;
        auto item = preview(ctx, Kind::Move, std::to_string(target.value()), "ui.army.order.move");
        item.primary_title = ctx.loc.format("ui.army.order.destination");
        item.primary = move->destination;
        item.secondary_title = ctx.loc.format("ui.army.order.arrival");
        item.secondary = move->arrival;
        if (move->days) {
            if (move->speed.empty()) {
                item.explanation = *move->days == 0 ? ctx.loc.format("ui.army.order.stop_here")
                                                    : ctx.loc.format("ui.army.order.reroute",
                                                                     {loc::Arg("days", *move->days)});
            } else {
                item.explanation = ctx.loc.format("ui.army.order.march",
                                                  {loc::Arg("days", *move->days),
                                                   loc::Arg("branch", move->limiting_branch),
                                                   loc::Arg("speed", move->speed)});
            }
            item.warning =
                ctx.loc.format("ui.army.order.arrival_supply",
                               {loc::Arg("value", format_decimal(ctx.loc, move->end_supply_x100, 2))});
        }
        if (move->victory_pm) {
            if (!item.warning.empty())
                item.warning += " ";
            item.warning += ctx.loc.format(
                "ui.army.order.victory", {loc::Arg("value", format_decimal(ctx.loc, *move->victory_pm, 1))});
        }
        item.denial = move->denial;
        out.choices.push_back(
            {std::move(item),
             move->denial.empty() && move->days
                 ? std::optional<Command>{Command{ctx.viewer, cmd::OrderMove{id, target, 0}}}
                 : std::nullopt});
        // A missing forecast cannot become an enabled UI choice even when route validation succeeded.
        if (!out.choices.back().command && out.choices.back().preview.denial.empty())
            out.choices.back().preview.denial = ctx.loc.format("army.denial.no_path");
        out.destinations.push_back(std::move(*move));
    }
    if (out.destinations.empty())
        unavailable(ctx, out, Kind::Move, "ui.army.order.choose_destination");

    if (unit->pos_kind == PosKind::InProvince && visible_military_province(ctx, unit->province)) {
        const cmd::OrderSiege command{id, unit->province, 1};
        auto item = preview(ctx, Kind::Siege, std::to_string(unit->province.value()), "ui.army.order.siege");
        item.primary_title = ctx.loc.format("ui.army.order.destination");
        item.primary = army_province(ctx, unit->province);
        add(ctx,
            out,
            std::move(item),
            {ctx.viewer, command},
            check_siege(ctx.world, ctx.viewer, command, &rules));
    } else {
        unavailable(ctx, out, Kind::Siege, "ui.army.order.siege_location");
    }

    bool partner = false;
    for (const auto other_id : ctx.world.armies_in(unit->province)) {
        const auto* other = own_army(ctx, other_id);
        if (!other || other_id == id)
            continue;
        const cmd::MergeArmies command{id, other_id};
        const auto reasons = check_merge(ctx.world, rules, ctx.viewer, command);
        if (!reasons.empty())
            continue;
        auto item = preview(ctx, Kind::Merge, std::to_string(other_id), "ui.army.order.merge");
        item.primary_title = regiment(ctx, id);
        item.primary = troops(ctx, unit->size());
        item.secondary_title = regiment(ctx, other_id);
        item.secondary = troops(ctx, other->size());
        item.warning =
            ctx.loc.format("ui.army.order.merged_strength", {loc::Arg("n", unit->size() + other->size())});
        add(ctx, out, std::move(item), {ctx.viewer, command}, reasons);
        partner = true;
    }
    if (!partner)
        unavailable(ctx, out, Kind::Merge, "ui.army.order.no_partner");

    bool split = false;
    for (const auto infantry : selection.detach_infantry) {
        if (infantry > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
            std::ranges::any_of(out.choices, [&](const auto& choice) {
                return choice.preview.kind == Kind::Split &&
                       choice.preview.infantry == static_cast<int>(infantry);
            }))
            continue;
        const cmd::SplitArmy command{id, {infantry, 0, 0, 0}, {}};
        auto item = preview(ctx, Kind::Split, key, "ui.army.order.split");
        item.infantry = static_cast<int>(infantry);
        item.primary_title = ctx.loc.format("ui.army.order.remaining");
        item.primary = troops(ctx, unit->size() - std::min<std::uint64_t>(unit->size(), infantry));
        item.secondary_title = ctx.loc.format("ui.army.order.detachment");
        item.secondary = troops(ctx, infantry);
        add(ctx,
            out,
            std::move(item),
            {ctx.viewer, command},
            check_split(ctx.world, rules, ctx.rules.court, ctx.viewer, command));
        split = true;
    }
    if (!split)
        unavailable(ctx, out, Kind::Split, "ui.army.order.choose_amount");

    const cmd::DisbandArmy dismiss{id, cmd::ArmyDisbandReason::Owner};
    auto item = preview(ctx, Kind::Dismiss, key, "ui.army.order.dismiss");
    item.primary_title = regiment(ctx, id);
    item.primary = troops(ctx, unit->size());
    item.warning = ctx.loc.format("ui.army.order.dismiss_warning");
    add(ctx,
        out,
        std::move(item),
        {ctx.viewer, dismiss},
        check_disband(ctx.world, rules, ctx.viewer, dismiss));
    out.front_denial =
        army_denial(ctx,
                    unit->pos_kind == PosKind::OnFront
                        ? check_front_recall(ctx.world, rules, ctx.viewer, {id, cmd::FrontRecall::Owner})
                        : check_front_assignment(ctx.world, rules, ctx.viewer, {id, kNorthFront}));
    return out;
}
}  // namespace

void fill_army_orders(const ArmyContext& ctx, ArmyId id, const ArmySelection& selection, ui::ArmyView& view) {
    auto result = orders(ctx, id, selection);
    view.panel.previews.clear();
    view.panel.previews.reserve(result.choices.size());
    for (auto& choice : result.choices)
        view.panel.previews.push_back(std::move(choice.preview));
    view.destinations = std::move(result.destinations);
    view.front_denial = std::move(result.front_denial);
}

std::optional<Command> army_order(const ArmyContext& ctx,
                                  ArmyId id,
                                  const ArmySelection& selection,
                                  const ui::ArmyOrderRequest& request) {
    if (request.regiment != std::to_string(id) || request.revision != selection.revision)
        return std::nullopt;
    auto result = orders(ctx, id, selection);
    for (auto& choice : result.choices) {
        const auto& item = choice.preview;
        if (item.kind == request.kind && item.target == request.target && item.infantry == request.infantry &&
            item.denial.empty())
            return std::move(choice.command);
    }
    return std::nullopt;
}

}  // namespace pat::game
