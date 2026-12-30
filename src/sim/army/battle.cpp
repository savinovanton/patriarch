// E16-T09. ResolveBattle is a receipt for a single encounter. The next command boundary
// commits the recorded outcome, including the decision to retreat, without drawing again.
#include "pat/core/assert.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/routes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <limits>
#include <variant>

#include "../sorted_rows.hpp"
#include "assault_internal.hpp"
#include "battle_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {

// Daily supply and monthly desertion apply after the battle receipts on the same boundary.
// Project only units that have fought, keeping the sequence of multi-army engagements.
std::vector<Army>
battle::changes(const World& world, const ArmyRules& rules, std::span<const Command> orders) {
    std::vector<Army> changed;
    if (world.army_index().contested.empty())
        return changed;
    for (const auto& order : orders) {
        const auto* receipt = std::get_if<cmd::ResolveBattle>(&order.payload);
        if (!receipt || !receipt->report || receipt->report->kind == BattleKind::Assault)
            continue;
        const auto& report = *receipt->report;
        for (std::size_t i = 0; i < report.sides.size(); ++i) {
            const auto id = report.sides[i].army;
            auto at = std::ranges::lower_bound(changed, id, {}, &Army::id);
            if (at == changed.end() || at->id != id) {
                const auto* current = world.find_army(id);
                if (!current)
                    continue;
                at = changed.insert(at, *current);
            }
            *at = battle::aftermath(rules, *at, report, i);
        }
    }
    return changed;
}

Army battle::aftermath(const ArmyRules& rules, Army unit, const BattleReport& report, std::size_t i) {
    return aftermath(rules, unit, report.sides[i], report.winner_side == i, report.retreat_to);
}

Army battle::aftermath(
    const ArmyRules& rules, Army unit, const BattleSide& side, bool won, ProvinceId retreat) {
    for (std::size_t k = 0; k < kBranchCount; ++k)
        unit.comp[k] -= side.losses[k];
    unit.morale_x100 = side.morale_after;
    const auto gain = won ? rules.battle_experience_winner : rules.battle_experience_loser;
    unit.experience = static_cast<std::uint8_t>(std::min<int>(kMaxQuality, unit.experience + gain));
    if (unit.battles < std::numeric_limits<std::uint16_t>::max())
        ++unit.battles;
    if (won && unit.wins < unit.battles)
        ++unit.wins;
    if (side.fate != CommanderFate::Unharmed)
        unit.commander = {};
    if (unit.size() < minimum_army_size(rules, unit.tag) || unit.size() == 0) {
        unit.pos_kind = PosKind::None;
    } else if (!won && retreat.valid()) {
        unit.pos_kind = PosKind::OnEdge;
        unit.to = retreat;
    }
    return unit;
}

namespace {
using D = ArmyDenial;

ArmyDenial check_battle(const World& world,
                        DynastyId actor,
                        const cmd::ResolveBattle& command,
                        const CommandContent& content) {
    if (actor.valid())
        return D::NotSystem;
    if (!world.army_enabled())
        return D::ArmyOff;
    if (!command.report || (!content.army_routes && command.report->kind != BattleKind::Assault))
        return D::BadArgument;
    const auto& report = *command.report;
    if (world.army().meta.next_report_seq == detail::kMaxCounter)
        return D::TableFull;
    if (report.seq != world.army().meta.next_report_seq || world.battle_report_problem(report) ||
        report.date < world.today() - 1 || report.x < -1000 || report.x > 1000 ||
        report.winner_side != (report.roll < report.p_win_pm ? 0 : 1) ||
        (report.kind != BattleKind::Field && report.kind != BattleKind::Relief &&
         report.kind != BattleKind::Assault))
        return D::BadArgument;
    if (report.kind == BattleKind::Assault) {
        return assault::matches(world, movement::rules_of(content), content.army_routes, report)
                   ? D::None
                   : D::BadArgument;
    }
    const auto& attacker = report.sides[0];
    const auto& defender = report.sides[1];
    if (!hostile({attacker.owner_kind, attacker.owner}, {defender.owner_kind, defender.owner}))
        return D::WarForbidden;
    if (report.kind == BattleKind::Relief) {
        const auto* siege = world.find_siege(report.siege);
        if (!siege || siege->province != report.province || siege->lead_army != defender.army ||
            attacker.owner_kind != OwnerKind::Rebels)
            return D::BadArgument;
    } else if (report.siege != 0) {
        return D::BadArgument;
    }
    // A previous encounter in this same queue can have changed either side. Check both snapshots
    // before applying a single loss. Passage is decided on the battle day, like a normal departure.
    for (std::size_t i = 0; i < report.sides.size(); ++i) {
        const auto& side = report.sides[i];
        const auto* unit = world.find_army(side.army);
        if (!unit)
            return D::UnknownArmy;
        if (unit->pos_kind != PosKind::InProvince || unit->province != report.province ||
            unit->owner_kind != side.owner_kind || unit->owner != side.owner ||
            unit->comp != side.comp_before || unit->morale_x100 != side.morale_before ||
            unit->commander != side.commander || side.base_power < 0 || side.power < 0)
            return D::BadArgument;
        if (i != report.winner_side && report.retreat_to.valid()) {
            const auto& rules = movement::rules_of(content);
            const auto survivor = battle::aftermath(rules, *unit, report, i);
            if (survivor.pos_kind != PosKind::OnEdge ||
                !movement::edge_arrival(*content.army_routes, rules, survivor, survivor.to, world.today()))
                return D::NoPath;
        }
    }
    return D::None;
}
}  // namespace

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::ResolveBattle& command,
                                                  const CommandContent& content) {
    if (const auto error = check_battle(world, actor, command, content); error != D::None)
        return verdict({{error}});
    return core::Result<void, CommandError>::ok();
}

void apply_command(World& world,
                   const cmd::ResolveBattle& command,
                   const CommandContent& content,
                   UnitJournal journal) {
    const auto& report = *command.report;
    const auto& rules = movement::rules_of(content);
    PAT_VERIFY(world.append_battle_report(report) == report.seq);
    // An assault side aggregates the investing units. AdvanceSiege immediately follows
    // this report and commits the split losses together with the fortress and siege rows.
    if (report.kind == BattleKind::Assault)
        return;
    for (std::size_t i = 0; i < report.sides.size(); ++i) {
        const auto id = report.sides[i].army;
        auto unit = battle::aftermath(rules, *world.find_army(id), report, i);
        const auto* siege = world.find_siege_at(report.province);
        if (siege && siege->lead_army == id && (i != report.winner_side || unit.pos_kind == PosKind::None))
            PAT_VERIFY(world.remove_siege(siege->id));
        if (unit.pos_kind == PosKind::None) {
            apply_command(world, cmd::DisbandArmy{id, cmd::ArmyDisbandReason::Defeated}, content, journal);
            continue;
        }
        if (const auto* orders = world.find_army_orders(id);
            orders && (i != report.winner_side || orders->items[0].kind != OrderKind::Siege))
            PAT_VERIFY(world.clear_army_orders(id));
        if (unit.pos_kind == PosKind::OnEdge) {
            unit.arrive_on =
                *movement::edge_arrival(*content.army_routes, rules, unit, unit.to, world.today());
        }
        PAT_VERIFY(world.update_army(unit));
    }
}
}  // namespace pat::sim::army
