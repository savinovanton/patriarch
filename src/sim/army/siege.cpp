// E16-T11/T21. Project the day's field battles and supply before the weekly step.
// Only a valid ordered assault draws randomness. The next boundary consumes its
// immutable combat report before committing the siege and individual losses.
#include "pat/sim/army/siege.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

#include "../sorted_rows.hpp"
#include "assault_force.hpp"
#include "assault_internal.hpp"
#include "attrition_internal.hpp"
#include "battle_internal.hpp"
#include "movement.hpp"
#include "upkeep_internal.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;
using End = cmd::SiegeEnd;

bool due(const Siege& siege, Date date) {
    return siege.started <= date && is_weekly_slot(siege.id, date) &&
           (siege.last_week == kNoDate || siege.last_week < date);
}

std::vector<Army>
participants(const World& world, const Siege& siege, Date day, std::span<const Army> units) {
    std::vector<Army> result;
    for (const auto id : world.armies_in(siege.province)) {
        const auto row = std::ranges::lower_bound(units, id, {}, &Army::id);
        if (row == units.end() || row->id != id || row->pos_kind != PosKind::InProvince ||
            row->province != siege.province || row->side() != siege.side() || row->expired(day) ||
            (row->flags & (kArmyTraining | kArmyResting)))
            continue;
        if (!assault::investing(siege, id, world.find_army_orders(id)))
            continue;
        result.push_back(*row);
    }
    return result;
}

struct Plan {
    SiegeWeek week;
    cmd::AdvanceSiege receipt;
    const BattleReport* assault_report = nullptr;
};

const BattleReport* last_assault(const World& world, const Siege& siege, Date day) {
    const auto& reports = world.army().battle_log;
    if (reports.empty())
        return nullptr;
    const auto& report = reports.back();
    if (report.kind != BattleKind::Assault || report.siege != siege.id || report.date != day)
        return nullptr;
    return &report;
}

std::optional<Plan> plan_week(const World& world,
                              const ArmyRules& rules,
                              const Siege& row,
                              Date day,
                              std::span<const Army> units,
                              const BattleReport* planned = nullptr) {
    const auto* fort = world.find_fortress(row.province);
    if (!fort || fort->holder != FortHolder::Rebels || !due(row, day))
        return std::nullopt;
    const auto attacking = participants(world, row, day, units);
    if (std::ranges::find(attacking, row.lead_army, &Army::id) == attacking.end())
        return std::nullopt;  // An earlier receipt has already lifted this siege.
    const auto* report = planned;
    if (row.assault_ordered == assault::kOrdered && !report) {
        report = last_assault(world, row, day);
        if (!report || report->sides[0].comp_before != assault::combine(attacking, row.lead_army).comp ||
            report->sides[1].comp_before != assault::garrison(*fort).comp)
            return std::nullopt;
    }
    auto week = report ? assault::resolve(rules, row, *fort, attacking, *report)
                       : siege_week(rules, row, *fort, attacking, is_winter(day));
    if (!report) {
        week.siege.last_week = day;
        week.siege.assault_ordered = 0;
    }

    cmd::AdvanceSiege receipt;
    receipt.siege = row.id;
    if (report)
        receipt.step = cmd::SiegeStep::Assault;
    receipt.province = row.province;
    receipt.progress_pm = week.siege.progress_pm;
    receipt.wall_pm = week.fortress.wall_pm;
    receipt.stores_days = week.fortress.stores_days;
    receipt.stage = week.siege.stage;
    receipt.garrison_loss = fort->garrison - week.fortress.garrison;
    receipt.losses.reserve(attacking.size());
    ArmyId surviving = 0;
    for (std::size_t i = 0; i < attacking.size(); ++i) {
        const auto& unit = attacking[i];
        const auto& loss = week.attacker_losses[i];
        receipt.losses.push_back({unit.id, loss});
        if (attrition::after_losses(rules, unit, loss).pos_kind != PosKind::None &&
            (surviving == 0 || unit.id == row.lead_army))
            surviving = unit.id;
    }
    if (report && report->winner_side == 0) {
        receipt.step = cmd::SiegeStep::End;
        receipt.end_kind = End::Assault;
    } else if (!surviving || week.capitulated) {
        receipt.step = cmd::SiegeStep::End;
        receipt.end_kind = surviving ? End::Capitulation : End::Abandoned;
    } else {
        week.siege.lead_army = surviving;
    }
    return Plan{std::move(week), std::move(receipt), report};
}

bool cancelled_by(const cmd::ResolveBattle& battle, const Siege& siege) {
    return battle.report && battle.report->kind == BattleKind::Relief && battle.report->siege == siege.id &&
           battle.report->winner_side == 0;
}

class SiegeSystem final : public System {
public:
    std::string_view name() const override { return "army.siege"; }
    Cadence cadence() const override { return Cadence::Daily; }
    void run(World& world, TickContext& tick) override {
        if (!world.army_enabled() || !world.economy_present() || !tick.content || world.army().sieges.empty())
            return;
        const auto& rules = movement::rules_of(*tick.content);
        std::optional<std::vector<Army>> projected;
        auto seq = world.army().meta.next_report_seq;
        for (const auto& order : tick.emitted) {
            if (const auto* battle = std::get_if<cmd::ResolveBattle>(&order.payload);
                battle && battle->report && battle->report->seq == seq && seq != detail::kMaxCounter)
                ++seq;
        }
        for (const auto& siege : world.army().sieges) {
            if (!due(siege, tick.date))
                continue;
            // A trapped loser may still stand in the province. The relief victory ends the siege
            // even in that case, before a second order could claim the same fortress.
            if (std::ranges::any_of(tick.emitted, [&](const Command& command) {
                    const auto* battle = std::get_if<cmd::ResolveBattle>(&command.payload);
                    return battle && cancelled_by(*battle, siege);
                }))
                continue;
            if (!projected)
                projected = attrition::project_units(world, rules, tick.content->army_routes, tick.emitted);
            std::shared_ptr<const BattleReport> report;
            if (siege.assault_ordered == assault::kOrdered) {
                const auto* fort = world.find_fortress(siege.province);
                const auto troops = participants(world, siege, tick.date, *projected);
                if (!fort || fort->holder != FortHolder::Rebels || seq == detail::kMaxCounter ||
                    std::ranges::find(troops, siege.lead_army, &Army::id) == troops.end())
                    continue;
                const auto roll = world.rng().stream("army.battle").next_u64();
                report = std::make_shared<const BattleReport>(assault::encounter(world,
                                                                                 rules,
                                                                                 tick.content->army_routes,
                                                                                 siege,
                                                                                 *fort,
                                                                                 troops,
                                                                                 tick.date,
                                                                                 seq++,
                                                                                 roll,
                                                                                 nullptr,
                                                                                 tick.emitted));
            }
            auto plan = plan_week(world, rules, siege, tick.date, *projected, report.get());
            if (!plan)
                continue;
            const auto end = plan->receipt.end_kind;
            if (report)
                tick.emit({{}, cmd::ResolveBattle{report}});
            tick.emitted.push_back({{}, std::move(plan->receipt)});
            if (report)
                battle::commander_effects(world, tick, rules, *report);
            if (end == End::Capitulation || end == End::Assault) {
                if (rules.siege_retake_control)
                    tick.emit({{},
                               cmd::AdjustProvinceControl{
                                   siege.province, core::Fixed32::from_int(rules.siege_retake_control)}});
                const auto unrest =
                    rules.siege_retake_unrest + (end == End::Assault ? rules.siege_assault_unrest : 0);
                if (unrest)
                    tick.emit(
                        {{}, cmd::AdjustProvinceUnrest{siege.province, core::Fixed32::from_int(unrest)}});
            }
        }
    }
};
}  // namespace

bool assault::matches(const World& world,
                      const ArmyRules& rules,
                      const Routes* routes,
                      const BattleReport& report) {
    const auto* siege = world.find_siege(report.siege);
    if (!siege || siege->assault_ordered != kOrdered || report.date != world.today() - 1 ||
        siege->province != report.province || !due(*siege, report.date) ||
        last_assault(world, *siege, report.date))
        return false;
    const auto* fort = world.find_fortress(report.province);
    if (!fort || fort->holder != FortHolder::Rebels)
        return false;
    const auto units = participants(world, *siege, report.date, world.army().armies);
    if (std::ranges::find(units, siege->lead_army, &Army::id) == units.end())
        return false;
    // The receipt keeps d0 and the actual commander fate. d1/d2 are never rerolled.
    auto expected =
        encounter(world, rules, routes, *siege, *fort, units, report.date, report.seq, report.roll);
    expected.sides[0].fate = report.sides[0].fate;
    return expected == report;
}

std::optional<BattleReport> assault_forecast(
    const World& world, const ArmyRules& rules, SiegeId id, const Routes* routes, economy::Breakdown* out) {
    const auto* siege = world.find_siege(id);
    if (!siege)
        return std::nullopt;
    const auto* fort = world.find_fortress(siege->province);
    if (!fort || fort->holder != FortHolder::Rebels)
        return std::nullopt;
    auto slot = world.today();
    while (!due(*siege, slot))
        slot = slot + 1;
    const auto units = participants(world, *siege, slot, world.army().armies);
    if (std::ranges::find(units, siege->lead_army, &Army::id) == units.end())
        return std::nullopt;
    return assault::encounter(world, rules, routes, *siege, *fort, units, slot, 0, std::nullopt, out);
}

std::optional<SiegeWeek> siege_forecast(const World& world,
                                        const ArmyRules& rules,
                                        SiegeId id,
                                        economy::Breakdown* progress,
                                        std::optional<unsigned>* weeks) {
    if (weeks)
        weeks->reset();
    const auto* siege = world.find_siege(id);
    if (!siege)
        return std::nullopt;
    const auto* fort = world.find_fortress(siege->province);
    if (!fort)
        return std::nullopt;
    auto slot = world.today();
    while (!due(*siege, slot))
        slot = slot + 1;
    const auto attacking = participants(world, *siege, slot, world.army().armies);
    if (std::ranges::find(attacking, siege->lead_army, &Army::id) == attacking.end())
        return std::nullopt;
    std::optional<SiegeWeek> first;
    // The projected rows are local. Only the attrition and time within the investment
    // are known. Relief, supply, reinforcements and future orders can change the date.
    if (weeks && siege->assault_ordered != assault::kOrdered) {
        auto row = *siege;
        auto fortress = *fort;
        auto troops = attacking;
        for (unsigned count = 1; !troops.empty(); ++count) {
            const auto step =
                siege_week(rules, row, fortress, troops, is_winter(slot), count == 1 ? progress : nullptr);
            if (count == 1)
                first = step;
            for (std::size_t i = 0; i < troops.size(); ++i)
                troops[i] = attrition::after_losses(rules, troops[i], step.attacker_losses[i]);
            std::erase_if(troops, [](const auto& army) { return army.pos_kind == PosKind::None; });
            if (troops.empty())
                break;
            if (step.capitulated) {
                *weeks = count;
                break;
            }
            row = step.siege;
            fortress = step.fortress;
            slot = slot + 7;
            std::erase_if(troops, [slot](const auto& army) { return army.expired(slot); });
        }
        return first;
    }
    return siege_week(rules, *siege, *fort, attacking, is_winter(slot), progress);
}

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::AdvanceSiege& receipt,
                                                  const CommandContent& content) {
    if (actor.valid())
        return verdict({{D::NotSystem}});
    if (!world.army_enabled() || !world.economy_present())
        return verdict({{D::ArmyOff}});
    const auto* siege = world.find_siege(receipt.siege);
    if (!siege || siege->province != receipt.province || siege->started >= world.today())
        return verdict({{D::BadArgument}});
    const auto plan =
        plan_week(world, movement::rules_of(content), *siege, world.today() - 1, world.army().armies);
    if (!plan || plan->receipt != receipt)
        return verdict({{D::BadArgument}});
    return core::Result<void, CommandError>::ok();
}

void apply_command(World& world,
                   const cmd::AdvanceSiege& receipt,
                   const CommandContent& content,
                   UnitJournal journal) {
    const auto& rules = movement::rules_of(content);
    const auto plan =
        plan_week(world, rules, *world.find_siege(receipt.siege), world.today() - 1, world.army().armies);
    PAT_VERIFY(plan.has_value());
    auto fortress = plan->week.fortress;
    if (receipt.end_kind == End::None) {
        // Hand off a dissolved lead first. The world never observes a siege without an army.
        PAT_VERIFY(world.update_siege(plan->week.siege));
    } else {
        PAT_VERIFY(world.remove_siege(receipt.siege));
        if (receipt.end_kind == End::Capitulation || receipt.end_kind == End::Assault) {
            fortress.holder = FortHolder::Owner;
            fortress.garrison = std::min(fortress.garrison_max,
                                         static_cast<std::uint32_t>(rules.siege_garrison_after_retake));
        }
    }
    PAT_VERIFY(world.set_fortress(fortress));
    for (const auto& loss : receipt.losses) {
        if (!plan->assault_report && !army_size(loss.loss))
            continue;
        const auto& before = *world.find_army(loss.army);
        const auto unit = plan->assault_report
                              ? assault::aftermath(rules, before, loss.loss, *plan->assault_report)
                              : attrition::after_losses(rules, before, loss.loss);
        if (unit.pos_kind == PosKind::None) {
            apply_command(
                world, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}, content, journal);
        } else {
            PAT_VERIFY(world.update_army(unit));
        }
    }
}

void install_army_siege_system(Simulation& simulation) {
    simulation.add_system(std::make_unique<SiegeSystem>());
}
}  // namespace pat::sim::army
