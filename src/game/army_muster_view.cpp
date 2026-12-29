#include "pat/game/army_muster_view.hpp"

#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/world.hpp"
#include "pat/ui/text.hpp"

#include <algorithm>
#include <string_view>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;
using Mode = ui::ArmyMusterMode;
using loc::Arg;

std::string text(const ArmyContext& ctx, std::string_view key, std::initializer_list<Arg> args = {}) {
    return ctx.loc.format(std::string("ui.muster.") + std::string(key), args);
}

cmd::RaiseArmy raise_request(const ArmyContext& ctx, const ui::ArmyMusterRequest& request) {
    cmd::RaiseArmy command;
    command.dynasty = ctx.viewer;
    command.province = ProvinceId(request.province);
    command.tag = request.mode == Mode::Levy ? ArmyTag::Levy : ArmyTag::Regular;
    command.comp = request.composition;
    command.commander = request.commander_selected ? CharacterId(request.commander) : CharacterId{};
    return command;
}

std::string composition(const ArmyContext& ctx, const Composition& comp) {
    std::string result;
    for (std::size_t k = 0; k < comp.size(); ++k) {
        if (!result.empty())
            result += text(ctx, "separator");
        result += text(ctx,
                       "branch",
                       {Arg("name", ctx.loc.format(branch_key(static_cast<Branch>(k)))),
                        Arg("n", ui::format_number(ctx.loc, comp[k]))});
    }
    return result;
}

std::string money(const ArmyContext& ctx, std::int64_t amount) {
    return ui::format_hundredths(ctx.loc, amount, ui::HundredthsStyle::Roubles);
}

Denials reasons(const ArmyContext& ctx, const ui::ArmyMusterRequest& request) {
    const auto& rules = military_rules(ctx);
    if (request.mode == Mode::Commander)
        return check_assign(
            ctx.world, rules, ctx.rules.court, ctx.viewer, {request.army, CharacterId(request.commander)});
    return check_raise(ctx.world, rules, ctx.rules.court, ctx.viewer, raise_request(ctx, request));
}
}  // namespace

std::optional<ui::ArmyMusterView>
build_army_muster_view(const ArmyContext& ctx, const ui::ArmyMusterRequest& request, std::uint64_t revision) {
    if (!army_available(ctx) || request.mode < Mode::Regular || request.mode > Mode::Commander)
        return std::nullopt;
    const auto* unit = request.mode == Mode::Commander ? own_army(ctx, request.army) : nullptr;
    if (request.mode == Mode::Commander && !unit)
        return std::nullopt;

    ui::ArmyMusterView view;
    view.request = request;
    view.revision = revision;
    const auto& rules = military_rules(ctx);
    const Owner owner{OwnerKind::Dynasty, ctx.viewer};
    const auto tag = unit ? unit->tag : request.mode == Mode::Levy ? ArmyTag::Levy : ArmyTag::Regular;
    view.title = text(ctx,
                      request.mode == Mode::Commander ? "commander_title"
                      : request.mode == Mode::Levy    ? "levy_title"
                                                      : "regular_title");
    view.subtitle = text(ctx, "preview", {Arg("date", format_date(ctx.loc, ctx.world.today()))});
    view.current_commander = army_person(ctx, unit ? unit->commander : CharacterId{});
    view.selected_commander = request.commander_selected ? army_person(ctx, CharacterId(request.commander))
                                                         : text(ctx, "choose_commander");
    view.commanders.push_back({ui::kArmyMusterNoSelection, text(ctx, "detach"), {}, {}});
    for (const auto person : ctx.world.members_of(ctx.viewer)) {
        if (!ctx.world.is_alive(person))
            continue;
        const auto denials =
            unit ? check_assign(ctx.world, rules, ctx.rules.court, ctx.viewer, {unit->id, person})
                 : check_commander(ctx.world, rules, ctx.rules.court, owner, person, 0, tag);
        view.commanders.push_back(
            {person.value(),
             army_person(ctx, person),
             text(ctx, "martial", {Arg("n", battle::commander_martial(ctx.world, person))}),
             army_denial(ctx, denials)});
    }
    for (const auto province : ctx.world.provinces_of(ctx.viewer))
        view.provinces.push_back({province.value(), army_province(ctx, province), {}, {}});
    std::ranges::sort(view.provinces, {}, &ui::ArmyMusterOption::id);
    std::ranges::sort(view.commanders.begin() + 1, view.commanders.end(), {}, &ui::ArmyMusterOption::id);

    view.denial = army_denial(ctx, reasons(ctx, request));
    if (request.mode == Mode::Commander) {
        if (!request.commander_selected)
            view.denial = text(ctx, "choose_commander");
        view.location = army_province(ctx, unit->province);
        view.strength = ui::format_number(ctx.loc, unit->size());
        view.composition = composition(ctx, unit->comp);
        view.consequences =
            text(ctx,
                 "assignment",
                 {Arg("before", view.current_commander), Arg("after", view.selected_commander)});
        view.limits =
            text(ctx,
                 "commander_rules",
                 {Arg("age", rules.muster_commander_age), Arg("skill", rules.muster_commander_martial)});
        return view;
    }

    const auto command = raise_request(ctx, request);
    const auto plan = plan_raise(ctx.world, rules, command);
    const auto size = army_size(plan.comp);
    const auto reserve = ctx.world.manpower(owner);
    const auto treasury = ctx.world.treasury(economy::AccountRef::of(ctx.viewer));
    const bool levy = request.mode == Mode::Levy;
    view.price = money(ctx, plan.equipment_kop);
    view.strength = ui::format_number(ctx.loc, size);
    view.location = plan.province.valid() ? army_province(ctx, plan.province) : text(ctx, "choose_province");
    view.composition = composition(ctx, plan.comp);
    view.resources = text(ctx,
                          "resources",
                          {Arg("reserve", ui::format_number(ctx.loc, reserve)),
                           Arg("used", ui::format_number(ctx.loc, levy ? 0 : size)),
                           Arg("treasury", money(ctx, treasury)),
                           Arg("price", view.price)});
    view.limits = text(ctx,
                       "limits",
                       {Arg("min", minimum_army_size(rules, tag)),
                        Arg("max", rules.limits_max_size),
                        Arg("count", ctx.world.army_count(owner)),
                        Arg("limit", rules.limits_dynasty),
                        Arg("size", view.strength)});
    if (levy) {
        view.training = text(ctx,
                             "levy_term",
                             {Arg("days", rules.levy_days),
                              Arg("date", format_date(ctx.loc, ctx.world.today() + rules.levy_days))});
        view.consequences = text(ctx,
                                 "levy_effects",
                                 {Arg("count", plan.levy_sources.size()),
                                  Arg("quality", rules.levy_quality),
                                  Arg("morale", rules.levy_morale_x100 / 100),
                                  Arg("mood", rules.levy_mood_nobles),
                                  Arg("cooldown", rules.levy_cooldown_days)});
    } else {
        view.training = text(ctx,
                             "training",
                             {Arg("days", plan.training_days),
                              Arg("date", format_date(ctx.loc, ctx.world.today() + plan.training_days))});
        view.consequences = text(ctx, "regular_effects");
    }
    return view;
}

std::optional<sim::Command> army_muster_command(const ArmyContext& ctx, const ui::ArmyMusterView& confirmed) {
    const auto current = build_army_muster_view(ctx, confirmed.request, confirmed.revision);
    if (!current || !current->denial.empty() || *current != confirmed)
        return std::nullopt;
    if (confirmed.request.mode == Mode::Commander)
        return Command{
            ctx.viewer,
            cmd::AssignCommander{confirmed.request.army, CharacterId(confirmed.request.commander)}};
    return Command{ctx.viewer, raise_request(ctx, confirmed.request)};
}
}  // namespace pat::game
