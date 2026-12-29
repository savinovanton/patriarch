#include "pat/core/assert.hpp"
#include "pat/sim/army/commands.hpp"
#include "pat/sim/world.hpp"

#include "movement.hpp"

namespace pat::sim::army {
namespace {
using D = ArmyDenial;

// Check an entire batch before charging any of its armies. The command carries yesterday's
// simultaneous allocation, so it must not recompute the pool after earlier batches took losses.
ArmyDenial check_batch(const World& world, DynastyId actor, const cmd::ApplyArmyAttrition& batch) {
    if (actor.valid())
        return D::NotSystem;
    if (!world.army_enabled())
        return D::ArmyOff;
    if (!world.exists(batch.province))
        return D::UnknownProvince;
    if (batch.reason != cmd::AttritionReason::Supply || batch.entries.empty() ||
        batch.entries.size() > cmd::kMaxAttritionEntries)
        return D::BadArgument;
    ArmyId previous = 0;
    for (const auto& entry : batch.entries) {
        const auto* row = world.find_army(entry.army);
        if (!row)
            return D::UnknownArmy;
        if (entry.army <= previous || row->pos_kind != PosKind::InProvince || row->province != batch.province)
            return D::BadArgument;
        previous = entry.army;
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
                                                  const CommandContent&) {
    if (const auto error = check_batch(world, actor, batch); error != D::None)
        return verdict({{error}});
    return core::Result<void, CommandError>::ok();
}

void apply_command(World& world, const cmd::ApplyArmyAttrition& batch, const CommandContent& content) {
    const auto& rules = movement::rules_of(content);
    for (const auto& entry : batch.entries) {
        auto unit = *world.find_army(entry.army);
        for (std::size_t k = 0; k < kBranchCount; ++k)
            unit.comp[k] -= entry.loss[k];
        if (army_size(entry.loss) && unit.size() < minimum_army_size(rules, unit.tag)) {
            if (const auto* siege = world.find_siege_at(batch.province); siege && siege->lead_army == unit.id)
                PAT_VERIFY(world.remove_siege(siege->id));
            apply_command(world, cmd::DisbandArmy{unit.id, cmd::ArmyDisbandReason::Dissolved}, content);
            continue;
        }
        unit.morale_x100 += entry.morale_delta;
        unit.supply_x100 = entry.supply_x100;
        PAT_VERIFY(world.update_army(unit));
    }
}
}  // namespace pat::sim::army
