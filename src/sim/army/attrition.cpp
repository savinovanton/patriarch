#include "pat/core/assert.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/upkeep.hpp"
#include "pat/sim/world.hpp"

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
    if ((!pay && batch.reason != cmd::AttritionReason::Supply) || batch.entries.empty() ||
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
        if (row->pos_kind != PosKind::InProvince)
            return D::BadArgument;
        if (entry.morale_delta > 0 || entry.morale_delta < -row->morale_x100 || entry.supply_x100 < 0 ||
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

Army attrition::aftermath(const ArmyRules& rules, Army unit, const cmd::AttritionEntry& entry) noexcept {
    unit = after_losses(rules, unit, entry.loss);
    if (unit.pos_kind == PosKind::None)
        return unit;
    unit.morale_x100 += entry.morale_delta;
    unit.supply_x100 = entry.supply_x100;
    unit.flags = static_cast<std::uint8_t>((unit.flags | entry.flags_set) & ~entry.flags_clear);
    unit.pay_arrears_months = entry.arrears;
    return unit;
}

void apply_command(World& world, const cmd::ApplyArmyAttrition& batch, const CommandContent& content) {
    const auto& rules = movement::rules_of(content);
    for (const auto& entry : batch.entries) {
        const auto unit = attrition::aftermath(rules, *world.find_army(entry.army), entry);
        if (unit.pos_kind == PosKind::None) {
            if (const auto* siege = world.find_siege_at(batch.province); siege && siege->lead_army == unit.id)
                PAT_VERIFY(world.remove_siege(siege->id));
            apply_command(world, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}, content);
            continue;
        }
        if (entry.flags_set & kArmyUnreliable) {
            if (const auto* queue = world.find_army_orders(unit.id);
                queue && queue->items[0].kind == OrderKind::Move)
                PAT_VERIFY(world.clear_army_orders(unit.id));
        }
        PAT_VERIFY(world.update_army(unit));
    }
}
}  // namespace pat::sim::army
