#include "pat/core/assert.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

#include "attrition_internal.hpp"
#include "movement.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;

// Check an entire batch before charging any of its armies. The command carries yesterday's
// simultaneous allocation, so it must not recompute the pool after earlier batches took losses.
ArmyDenial check_batch(const World& world,
                       DynastyId actor,
                       const cmd::ApplyArmyAttrition& batch,
                       const ArmyRules& rules) {
    if (actor.valid())
        return D::NotSystem;
    if (!world.army_enabled())
        return D::ArmyOff;
    if (!world.exists(batch.province))
        return D::UnknownProvince;
    const bool pay = batch.reason == cmd::AttritionReason::Pay;
    const bool event = batch.reason == cmd::AttritionReason::Event;
    if ((!pay && !event && batch.reason != cmd::AttritionReason::Supply) || batch.entries.empty() ||
        batch.entries.size() > cmd::kMaxAttritionEntries)
        return D::BadArgument;
    if (pay && (!world.economy_present() || world.army().meta.last_upkeep == kNoDate ||
                world.army().meta.last_upkeep != world.today() - 1))
        return D::BadArgument;
    ArmyId previous = 0;
    for (const auto& entry : batch.entries) {
        const auto* row = world.find_army(entry.army);
        if (!row)
            return D::UnknownArmy;
        if (entry.army <= previous || row->province != batch.province)
            return D::BadArgument;
        previous = entry.army;
        if (pay) {
            // The closing balance was sampled after settlement. Later commands may already
            // have changed it. Recheck the recorded arrears result against the actual unit.
            if (!upkeep_account(*row) || entry != pay_step(rules, *row, entry.arrears != 0))
                return D::BadArgument;
            continue;
        }
        if (event) {
            // Each effect changes one quantity. Absolute stock, flags and pay history are
            // under the supply and payroll systems' authority only.
            const auto fields =
                (entry.supply_x100 != 0) + (entry.morale_delta != 0) + (army_size(entry.loss) != 0);
            if (fields != 1 || entry.flags_set || entry.flags_clear || entry.arrears ||
                entry.morale_delta < -kMaxMoraleX100 || entry.morale_delta > kMaxMoraleX100 ||
                entry.supply_x100 < -kMaxMoraleX100 || entry.supply_x100 > kMaxMoraleX100)
                return D::BadArgument;
        } else if (row->pos_kind != PosKind::InProvince || entry.morale_delta > 0 ||
                   entry.morale_delta < -row->morale_x100 || entry.supply_x100 < 0 ||
                   entry.supply_x100 > kMaxMoraleX100 || entry.flags_set || entry.flags_clear ||
                   entry.arrears != row->pay_arrears_months)
            return D::BadArgument;
        for (std::size_t k = 0; k < kBranchCount; ++k)
            if (entry.loss[k] > row->comp[k])
                return D::BadArgument;
    }
    return D::None;
}
}  // namespace

core::Result<void, CommandError> validate_command(const World& world,
                                                  DynastyId actor,
                                                  const cmd::ApplyArmyAttrition& batch,
                                                  const CommandContent& content) {
    if (const auto error = check_batch(world, actor, batch, movement::rules_of(content)); error != D::None)
        return verdict({{error}});
    return core::Result<void, CommandError>::ok();
}

Army attrition::after_losses(const ArmyRules& rules, Army unit, const Composition& loss) noexcept {
    for (std::size_t k = 0; k < kBranchCount; ++k)
        unit.comp[k] -= loss[k];
    if (army_size(loss) && (unit.size() == 0 || unit.size() < minimum_army_size(rules, unit.tag)))
        unit.pos_kind = PosKind::None;
    return unit;
}

Army attrition::aftermath(const ArmyRules& rules,
                          Army unit,
                          const cmd::AttritionEntry& entry,
                          cmd::AttritionReason reason) noexcept {
    unit = after_losses(rules, unit, entry.loss);
    if (unit.pos_kind == PosKind::None)
        return unit;
    if (reason == cmd::AttritionReason::Event) {
        unit.morale_x100 = std::clamp(unit.morale_x100 + entry.morale_delta, 0, kMaxMoraleX100);
        unit.supply_x100 = std::clamp(unit.supply_x100 + entry.supply_x100, 0, kMaxMoraleX100);
        return unit;
    }
    unit.morale_x100 += entry.morale_delta;
    unit.supply_x100 = entry.supply_x100;
    unit.flags = static_cast<std::uint8_t>((unit.flags | entry.flags_set) & ~entry.flags_clear);
    unit.pay_arrears_months = entry.arrears;
    return unit;
}

void apply_command(World& world,
                   const cmd::ApplyArmyAttrition& batch,
                   const CommandContent& content,
                   UnitJournal journal) {
    const auto& rules = movement::rules_of(content);
    for (const auto& entry : batch.entries) {
        const auto& original = *world.find_army(entry.army);
        const auto unit = attrition::aftermath(rules, original, entry, batch.reason);
        if (unit.pos_kind == PosKind::None) {
            if (const auto* siege = world.find_siege_at(batch.province); siege && siege->lead_army == unit.id)
                PAT_VERIFY(world.remove_siege(siege->id));
            apply_command(
                world, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}, content, journal);
            continue;
        }
        if (batch.reason == cmd::AttritionReason::Pay && !(original.flags & kArmyUnreliable) &&
            (unit.flags & kArmyUnreliable))
            journal.unreliable(unit);
        if (entry.flags_set & kArmyUnreliable) {
            if (const auto* queue = world.find_army_orders(unit.id);
                queue && queue->items[0].kind == OrderKind::Move)
                PAT_VERIFY(world.clear_army_orders(unit.id));
        }
        PAT_VERIFY(world.update_army(unit));
    }
}
}  // namespace pat::sim::army
