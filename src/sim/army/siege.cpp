// E16-T11. The weekly command is a receipt, not a second order to start the siege.
// No random stream participates. Read the battle and supply results from this day before
// issuing the receipt and validate it against the actual rows at the next boundary.
#include "pat/sim/army/siege.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/calendar.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

#include "attrition_internal.hpp"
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
        // A siege restored from the scenario API already names its lead, even without a queue.
        if (id != siege.lead_army) {
            const auto* orders = world.find_army_orders(id);
            if (!orders || orders->items[0].kind != OrderKind::Siege ||
                orders->items[0].target != siege.province)
                continue;
        }
        result.push_back(*row);
    }
    return result;
}

struct Plan {
    SiegeWeek week;
    cmd::AdvanceSiege receipt;
};

std::optional<Plan> plan_week(
    const World& world, const ArmyRules& rules, const Siege& row, Date day, std::span<const Army> units) {
    const auto* fort = world.find_fortress(row.province);
    if (!fort || fort->holder != FortHolder::Rebels || !due(row, day))
        return std::nullopt;
    const auto attacking = participants(world, row, day, units);
    if (std::ranges::find(attacking, row.lead_army, &Army::id) == attacking.end())
        return std::nullopt;  // An earlier receipt has already lifted this siege.
    auto week = siege_week(rules, row, *fort, attacking, is_winter(day));
    week.siege.last_week = day;

    cmd::AdvanceSiege receipt;
    receipt.siege = row.id;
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
    if (!surviving || week.capitulated) {
        receipt.step = cmd::SiegeStep::End;
        receipt.end_kind = surviving ? End::Capitulation : End::Abandoned;
    } else {
        week.siege.lead_army = surviving;
    }
    return Plan{std::move(week), std::move(receipt)};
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
            auto plan = plan_week(world, rules, siege, tick.date, *projected);
            if (!plan)
                continue;
            const auto end = plan->receipt.end_kind;
            tick.emitted.push_back({{}, std::move(plan->receipt)});
            if (end == End::Capitulation) {
                if (rules.siege_retake_control)
                    tick.emit({{},
                               cmd::AdjustProvinceControl{
                                   siege.province, core::Fixed32::from_int(rules.siege_retake_control)}});
                if (rules.siege_retake_unrest)
                    tick.emit({{},
                               cmd::AdjustProvinceUnrest{
                                   siege.province, core::Fixed32::from_int(rules.siege_retake_unrest)}});
            }
        }
    }
};
}  // namespace

std::optional<SiegeWeek>
siege_forecast(const World& world, const ArmyRules& rules, SiegeId id, economy::Breakdown* progress) {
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
        if (receipt.end_kind == End::Capitulation) {
            fortress.holder = FortHolder::Owner;
            fortress.garrison = std::min(fortress.garrison_max,
                                         static_cast<std::uint32_t>(rules.siege_garrison_after_retake));
        }
    }
    PAT_VERIFY(world.set_fortress(fortress));
    for (const auto& loss : receipt.losses) {
        if (!army_size(loss.loss))
            continue;
        const auto unit = attrition::after_losses(rules, *world.find_army(loss.army), loss.loss);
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
