// E16-T21. One assault report describes the entire attacking force and the
// fortress. Only the following siege receipt splits the losses between regiments.
#include "pat/core/assert.hpp"
#include "pat/sim/army/battle.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>

#include "assault_force.hpp"
#include "assault_internal.hpp"
#include "battle_internal.hpp"

namespace pat::sim::army::assault {

bool investing(const Siege& siege, ArmyId army, const Orders* orders) {
    return siege.lead_army == army || (orders && orders->count && orders->items[0].kind == OrderKind::Siege &&
                                       orders->items[0].target == siege.province);
}

bool ready(const Siege& siege, const Fortress& fortress, const ArmyRules& rules, Date date) {
    return siege.assault_ordered != kOrdered && !siege.assault_recovering(date) &&
           (siege.stage == SiegeStage::Breached || fortress.wall_pm <= rules.siege_breach_wall ||
            siege.progress_pm >= rules.siege_assault_min_progress);
}

BattleReport encounter(const World& world,
                       const ArmyRules& rules,
                       const Routes* routes,
                       const Siege& siege,
                       const Fortress& fortress,
                       std::span<const Army> units,
                       Date day,
                       ReportSeq seq,
                       std::optional<std::uint64_t> roll,
                       economy::Breakdown* out,
                       std::span<const Command> earlier) {
    auto force = combine(units, siege.lead_army);
    const auto defenders = garrison(fortress);
    BattleContext context;
    context.assault = true;
    if (routes)
        context.terrain = routes->terrain(siege.province);
    context.fort_level[1] = fortress.level;
    context.wall_pm[1] = fortress.wall_pm;
    // Earlier daily decisions are applied before this receipt. An officer who dies
    // there cannot lead the attack, earn a reward or receive a second cause of death.
    const auto martial = battle::projected_martial(world, force.commander, earlier);
    if (!martial)
        force.commander = {};
    context.martial[0] = martial.value_or(0);
    auto report = roll ? resolve_battle(rules, force, defenders, context, *roll, {})
                       : estimate_battle(rules, force, defenders, context, nullptr, nullptr, out);
    if (!roll && out) {
        out->add_term(economy::kRootNode,
                      siege_term::kAssaultReady,
                      0,
                      ready(siege, fortress, rules, world.today()) ? 1000 : 0);
        PAT_ASSERT(out->is_consistent(), "assault chance breakdown is inconsistent");
    }
    if (roll && force.size() != 0) {
        // Per-regiment caps can make an average of the resulting morale differ
        // from the result of applying the same delta to the average.
        std::uint64_t total = 0;
        for (const auto& unit : units) {
            total += unit.size() * static_cast<std::uint64_t>(
                                       assault_morale(rules, unit.morale_x100, report.winner_side == 0));
        }
        report.sides[0].morale_after = static_cast<std::int32_t>(total / force.size());
    }
    report.seq = seq;
    report.date = day;
    report.province = siege.province;
    report.siege = siege.id;
    return report;
}

Army aftermath(const ArmyRules& rules, Army unit, const Composition& losses, const BattleReport& report) {
    const bool victory = report.winner_side == 0;
    BattleSide regiment;
    regiment.losses = losses;
    regiment.morale_after = assault_morale(rules, unit.morale_x100, victory);
    if (unit.id == report.sides[0].army)
        regiment.fate = report.sides[0].fate;
    return battle::aftermath(rules, unit, regiment, victory, {});
}

SiegeWeek resolve(const ArmyRules& rules,
                  const Siege& siege,
                  const Fortress& fortress,
                  std::span<const Army> units,
                  const BattleReport& report) {
    SiegeWeek week{siege, fortress, false, {}};
    const auto lost = army_size(report.sides[0].losses);
    const auto defended = static_cast<std::uint32_t>(army_size(report.sides[1].losses));
    week.fortress.garrison -= defended;
    week.siege.losses_garrison = add_siege_losses(siege.losses_garrison, defended);
    week.siege.losses_besieger = add_siege_losses(siege.losses_besieger, lost);
    week.attacker_losses.reserve(units.size());
    for (const auto& row : split(units, report.sides[0].losses))
        week.attacker_losses.push_back(row.loss);
    if (report.winner_side != 0) {
        week.siege.progress_pm = static_cast<std::uint16_t>(
            std::max(0, static_cast<int>(siege.progress_pm) - rules.siege_failed_progress));
        week.siege.assault_ordered = Siege::kAssaultRepulsed;
        week.siege.last_week = report.date;
    }
    return week;
}
}  // namespace pat::sim::army::assault
