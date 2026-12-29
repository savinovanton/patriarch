#include "pat/sim/events/army_effects.hpp"

#include "pat/sim/army/commands.hpp"
#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/projection.hpp"
#include "pat/sim/army/rebel_math.hpp"
#include "pat/sim/army/rebels.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/events/army_triggers.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <tuple>
#include <utility>
#include <variant>

namespace pat::sim::events {
namespace {
using Status = EffectStatus;
using Owner = army::OwnerKind;
using Position = army::PosKind;

Status insurgents(const EffectEnv& env, Scope scope, std::span<const Word> args, std::vector<Command>& out) {
    const auto& world = *env.triggers.world;
    const ProvinceId province{scope.id};
    if (scope.kind != ScopeKind::Province || !world.exists(province))
        return Status::BadScope;
    if (!env.historical_anchor || !world.event_state().meta.anchors_enabled || args.empty() ||
        args.size() > 2)
        return Status::BadArgument;
    const auto& rules = army::rules_or_defaults(env.triggers.army);
    const auto count = whole_argument(args[0], rules.limits_min_rebels, rules.limits_max_size);
    const auto capture = effect_arg(args, 1);
    if (!count || (capture != 0 && capture != 1))
        return Status::BadArgument;
    for (const auto& queued : out) {
        const auto* prior = std::get_if<cmd::SpawnInsurgents>(&queued.payload);
        if (prior && prior->province == province)
            return Status::BadArgument;
    }
    const auto population = army::revolt_population(world, province);
    const auto order = [&](std::uint64_t roll) {
        const auto force =
            army::revolt_forces_at_size(rules, population, static_cast<std::uint32_t>(*count), roll);
        return cmd::SpawnInsurgents{province,
                                    army::kHistoricalUprising,
                                    force.comp,
                                    force.quality,
                                    static_cast<std::uint8_t>(capture)};
    };
    // Size, place and fortress eligibility are independent of the roll. Preview and refused
    // effects must not consume the event stream.
    const auto preview = order(0);
    CommandContent content;
    content.army = &rules;
    if (!army::validate_command(world, {}, preview, content))
        return Status::BadArgument;
    out.push_back({{}, env.rng ? order(env.rng->next_u64()) : preview});
    return Status::Issued;
}

Status raise(const TriggerEnv& env, Scope scope, std::span<const Word> args, std::vector<Command>& out) {
    const auto& world = *env.world;
    const bool dynasty = scope.kind == ScopeKind::Dynasty && world.exists(DynastyId(scope.id));
    if (!dynasty && !(scope.kind == ScopeKind::Realm && scope.id == 0))
        return Status::BadScope;
    if (args.size() != 4)
        return Status::BadArgument;
    const auto province = effect_scope_arg(args, 0, ScopeKind::Province);
    const auto branch = whole_argument(args[1], 0, static_cast<std::int32_t>(army::kBranchCount) - 1);
    const auto& rules = army::rules_or_defaults(env.army);
    const auto count = whole_argument(args[2], 1, rules.limits_max_size);
    const auto tag = whole_argument(args[3], 0, 2);
    if (!province || province->empty() || !world.exists(ProvinceId(province->id)) || !branch || !count ||
        !tag)
        return Status::BadArgument;
    cmd::RaiseArmy order;
    order.owner_kind = dynasty ? Owner::Dynasty : Owner::Crown;
    order.dynasty = dynasty ? DynastyId(scope.id) : DynastyId{};
    order.province = ProvinceId(province->id);
    order.tag = static_cast<army::ArmyTag>(*tag + 1);
    order.flags = cmd::kRaiseArmyFree;
    // A levy always comes from the eligible nobles and their retainers. A script cannot
    // bypass its size calculation, mood consequence or province cooldowns.
    if (order.tag != army::ArmyTag::Levy)
        order.comp[static_cast<std::size_t>(*branch)] = static_cast<std::uint32_t>(*count);
    if (!army::check_raise(world, rules, env.court, {}, order).empty())
        return Status::BadArgument;
    if (order.tag == army::ArmyTag::Levy && army::plan_raise(world, rules, order).province != order.province)
        return Status::BadArgument;
    out.push_back({{}, order});
    return Status::Issued;
}

Status disband(const TriggerEnv& env, Scope scope, std::span<const Word> args, std::vector<Command>& out) {
    const auto& world = *env.world;
    const ProvinceId province{scope.id};
    if (scope.kind != ScopeKind::Province || !world.exists(province))
        return Status::BadScope;
    if (args.size() != 1)
        return Status::BadArgument;
    const auto filter = whole_argument(args[0], 0, 3);
    if (!filter)
        return Status::BadArgument;
    const auto& rules = army::rules_or_defaults(env.army);
    const auto units = army::attrition::project_units(world, rules, env.army_routes, out);
    const auto start = out.size();
    for (const auto& unit : units) {
        if (unit.pos_kind != Position::InProvince || unit.province != province ||
            !army_owner_matches(unit.owner_kind, *filter))
            continue;
        const cmd::DisbandArmy order{unit.id, cmd::ArmyDisbandReason::Event};
        if (!army::check_disband(world, rules, {}, order).empty()) {
            out.resize(start);
            return Status::BadArgument;
        }
        out.push_back({{}, order});
    }
    return Status::Issued;
}

Status affect_units(const TriggerEnv& env,
                    std::uint16_t code,
                    Scope scope,
                    std::span<const Word> args,
                    std::vector<Command>& out) {
    const auto& world = *env.world;
    const bool province = scope.kind == ScopeKind::Province && world.exists(ProvinceId(scope.id));
    if (!province && !(scope.kind == ScopeKind::Dynasty && world.exists(DynastyId(scope.id))))
        return Status::BadScope;
    if (args.size() != 1)
        return Status::BadArgument;
    const bool casualties = code == kEffKillTroops;
    const auto value =
        casualties ? whole_argument(args.front(), 0, economy::kPermilleOne) : point_delta(args, 0);
    if (!value)
        return Status::BadArgument;
    if (*value == 0)
        return Status::Issued;
    const auto& rules = army::rules_or_defaults(env.army);
    auto units = army::attrition::project_units(world, rules, env.army_routes, out);
    std::erase_if(units, [&](const army::Army& unit) {
        if (province)
            return unit.pos_kind != Position::InProvince || unit.province != ProvinceId(scope.id);
        return unit.pos_kind == Position::None || unit.owner_kind != Owner::Dynasty ||
               unit.owner != DynastyId(scope.id);
    });
    std::ranges::sort(units, {}, [](const army::Army& unit) { return std::pair{unit.province, unit.id}; });
    // Group by location, ascending army id. Every command stays within the wire limit.
    cmd::ApplyArmyAttrition batch;
    const auto flush = [&] {
        if (batch.entries.empty())
            return;
        out.push_back({{}, std::move(batch)});
        batch = {};
    };
    for (const auto& unit : units) {
        cmd::AttritionEntry entry;
        entry.army = unit.id;
        if (casualties) {
            const auto lost = economy::mul_permille(static_cast<std::int64_t>(unit.size()), *value);
            if (!lost)
                continue;
            entry.loss = army::distribute_losses(rules, unit.comp, static_cast<std::uint32_t>(lost));
        } else if (code == kEffAdjustArmySupply) {
            entry.supply_x100 = *value;
        } else {
            entry.morale_delta = *value;
        }
        if (batch.province != unit.province || batch.entries.size() == cmd::kMaxAttritionEntries)
            flush();
        batch.reason = cmd::AttritionReason::Event;
        batch.province = unit.province;
        batch.entries.push_back(entry);
    }
    flush();
    return Status::Issued;
}
}  // namespace

std::optional<EffectStatus> army_effect_commands(const EffectEnv& env,
                                                 std::uint16_t code,
                                                 Scope target,
                                                 std::span<const Word> args,
                                                 std::vector<Command>& out) {
    if (code < kEffSpawnInsurgents || code > kEffSetFortress)
        return {};
    if (!env.triggers.world || !env.triggers.world->army_enabled())
        return Status::BadScope;
    switch (code) {
        case kEffSpawnInsurgents:
            return insurgents(env, target, args, out);
        case kEffRaiseTroops:
            return raise(env.triggers, target, args, out);
        case kEffDisbandTroops:
            return disband(env.triggers, target, args, out);
        case kEffAdjustArmyMorale:
        case kEffAdjustArmySupply:
        case kEffKillTroops:
            return affect_units(env.triggers, code, target, args, out);
        default:
            return army_front_effects(env, code, target, args, out);
    }
}
}  // namespace pat::sim::events
