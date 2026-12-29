#include "pat/game/army_reports.hpp"

#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/front_math.hpp"
#include "pat/sim/army/text.hpp"
#include "pat/sim/economy/money.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

namespace pat::game {
namespace {
using namespace sim;
using namespace sim::army;

std::string people(const ArmyContext& context, std::uint64_t value) {
    return format_breakdown_value(
        context.loc, economy::Unit::People, static_cast<std::int64_t>(value), false);
}

std::string date(const ArmyContext& context, Date value) {
    return value == kNoDate ? std::string{} : format_date(context.loc, value);
}

std::string fate(const ArmyContext& context, CommanderFate value) {
    switch (value) {
        case CommanderFate::Wounded:
            return context.loc.format("ui.army.report.fate.wounded");
        case CommanderFate::Killed:
            return context.loc.format("ui.army.report.fate.killed");
        default:
            return context.loc.format("ui.army.report.fate.unharmed");
    }
}

ui::BattleSideReportView side(const ArmyContext& context, const BattleSide& saved, bool winner) {
    ui::BattleSideReportView result;
    result.army = saved.army;
    result.owner = army_owner(context, {saved.owner_kind, saved.owner});
    result.commander = army_person(context, saved.commander);
    result.fate = fate(context, saved.fate);
    result.morale_before = format_decimal(context.loc, saved.morale_before, 2);
    result.morale_after = format_decimal(context.loc, saved.morale_after, 2);
    result.winner = winner;
    result.power = saved.power;
    result.people = army_size(saved.comp_before);
    result.lost = army_size(saved.losses);
    result.strength = people(context, result.people);
    result.losses = people(context, result.lost);
    for (std::size_t k = 0; k < kBranchCount; ++k)
        result.branches[k] = {context.loc.format(branch_key(static_cast<Branch>(k))),
                              saved.comp_before[k],
                              saved.losses[k],
                              people(context, saved.comp_before[k]),
                              people(context, saved.losses[k])};
    economy::Breakdown power, losses;
    battle_power_breakdown(saved, power);
    battle_losses_breakdown(saved, losses);
    result.power_explanation = army_explanation(context, power);
    result.losses_explanation = army_explanation(context, losses);
    return result;
}
}  // namespace

std::optional<ui::BattleReportView> build_battle_report_view(const ArmyContext& context, ReportSeq seq) {
    if (!army_available(context))
        return std::nullopt;
    const auto& reports = context.world.army().battle_log;
    const auto found = std::ranges::find(reports, seq, &BattleReport::seq);
    if (found == reports.end() || !visible_battle(context, *found))
        return std::nullopt;
    const auto& saved = *found;
    ui::BattleReportView result;
    result.report = seq;
    result.date = date(context, saved.date);
    result.province = army_province(context, saved.province);
    if (saved.retreat_to.valid() && (saved.sides[1U - saved.winner_side].owner == context.viewer ||
                                     visible_military_province(context, saved.retreat_to)))
        result.retreat_to = army_province(context, saved.retreat_to);
    const auto kind = saved.kind == BattleKind::Assault  ? "ui.army.report.kind.assault"
                      : saved.kind == BattleKind::Relief ? "ui.army.report.kind.relief"
                                                         : "ui.army.report.kind.field";
    result.kind = context.loc.format(kind);
    result.winner_side = saved.winner_side;
    result.p_win_pm = saved.p_win_pm;
    result.probability = format_breakdown_value(context.loc, economy::Unit::Permille, saved.p_win_pm, false);
    economy::Breakdown probability;
    battle_probability_breakdown(saved, probability);
    result.probability_explanation = army_explanation(context, probability);
    for (std::size_t i = 0; i < result.sides.size(); ++i)
        result.sides[i] = side(context, saved.sides[i], i == saved.winner_side);
    for (const auto& factor : battle_deciding_factors(saved)) {
        if (factor.contribution == 0)
            continue;
        result.deciding_factors.push_back({factor.code,
                                           factor.contribution,
                                           context.loc.format(economy::term_key(factor.code)),
                                           format_decimal(context.loc, factor.contribution, 0, true)});
    }
    return result;
}

std::optional<ui::FrontView> build_front_view(const ArmyContext& context) {
    if (!army_available(context))
        return std::nullopt;
    const auto* front = context.world.find_front(kNorthFront);
    if (!front)
        return std::nullopt;
    const auto& rules = military_rules(context);
    ui::FrontView result;
    result.front = front->front;
    result.state_code = static_cast<std::uint8_t>(front->state);
    const auto state = front->state == FrontState::War       ? "ui.army.front.state.war"
                       : front->state == FrontState::Tension ? "ui.army.front.state.tension"
                       : front->state == FrontState::Truce   ? "ui.army.front.state.truce"
                                                             : "ui.army.front.state.peace";
    result.state = context.loc.format(state);
    result.state_since = date(context, front->state_since);
    result.pressure_x100 = front->pressure_x100;
    result.enemy_x100 = front->enemy_x100;
    result.fatigue_x100 = front->fatigue_x100;
    result.pressure = format_decimal(context.loc, result.pressure_x100, 2);
    result.enemy = format_decimal(context.loc, result.enemy_x100, 2);
    result.fatigue = format_decimal(context.loc, result.fatigue_x100, 2);
    std::vector<FrontForce> forces;
    if (front->state == FrontState::War) {
        for (const auto& unit : context.world.army().armies) {
            if (unit.pos_kind != PosKind::OnFront || unit.front != front->front)
                continue;
            const auto martial = battle::commander_martial(context.world, unit.commander);
            forces.push_back({&unit, martial});
            result.people += unit.size();
            result.power = economy::saturating_add(result.power, front_power(rules, unit, martial));
            if (unit.owner_kind == OwnerKind::Dynasty && unit.owner == context.viewer) {
                result.own_people += unit.size();
            }
        }
    }
    result.summons_satisfied = result.own_people >= static_cast<std::uint64_t>(rules.front_call_min_size);
    result.defence = front_month(rules, *front, forces, 0).defence;
    result.strength = people(context, result.people);
    result.own_strength = people(context, result.own_people);
    result.power_value = format_decimal(context.loc, result.power, 0);
    result.defence_value = format_decimal(context.loc, result.defence, 0);
    if (const auto* own = context.world.find_front_contribution(front->front, context.viewer)) {
        result.contribution.points_x100 = own->points_x100;
        result.contribution.lost = own->losses;
        result.contribution.since = date(context, own->since);
        result.contribution.refusal_charged = (own->call_flags & kCallSuspicionCharged) != 0;
    }
    result.contribution.points = format_decimal(context.loc, result.contribution.points_x100, 2);
    result.contribution.losses = people(context, result.contribution.lost);
    result.summoned = front->state == FrontState::War && front->call_since != kNoDate;
    if (result.summoned) {
        const auto deadline = front->call_since + rules.front_call_grace_days;
        result.call_since = date(context, front->call_since);
        result.call_deadline = date(context, deadline);
        result.summons_overdue = !result.summons_satisfied && context.world.today() >= deadline;
    }
    result.summons = context.loc.format(!result.summoned           ? "ui.army.front.call.none"
                                        : result.summons_satisfied ? "ui.army.front.call.fulfilled"
                                        : result.summons_overdue   ? "ui.army.front.call.overdue"
                                                                   : "ui.army.front.call.pending");
    return result;
}

}  // namespace pat::game
