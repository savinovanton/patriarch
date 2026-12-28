#include "pat/sim/events/court.hpp"

#include "pat/sim/court/servants.hpp"
#include "pat/sim/court/tables.hpp"

#include <algorithm>
#include <limits>

namespace pat::sim::events {

void register_court_entries(Catalog& catalog) {
    const auto dynasty = scope_bit(ScopeKind::Dynasty);
    add_value(catalog, kValFavor, "favor", dynasty, "favor >= 60");
    add_effect(catalog,
               kEffAdjustFavor,
               "adjust_favor",
               dynasty,
               "adjust_favor = { delta = 2.5 service = 1 }",
               {arg_number("delta"), arg_number("service", false)});
    add_effect(catalog,
               kEffAdjustServantLoyalty,
               "adjust_servant_loyalty",
               dynasty,
               "adjust_servant_loyalty = { role = spy delta = -10 }",
               {arg_enum("role", {"steward", "spy", "secretary", "guard"}), arg_number("delta")});
}

TriggerResult eval_favor(const World& world, Scope scope) {
    const DynastyId dynasty(scope.id);
    if (scope.kind != ScopeKind::Dynasty || !world.exists(dynasty)) {
        return {0, false};
    }
    return {word_from_fixed(core::Fixed64::from_ratio(world.court_favor_x100(dynasty), 100)), true};
}

EffectStatus
adjust_favor_effect(const World& world, Scope target, std::span<const Word> args, std::vector<Command>& out) {
    const DynastyId dynasty(target.id);
    if (target.kind != ScopeKind::Dynasty || !world.exists(dynasty)) {
        return EffectStatus::BadScope;
    }
    constexpr auto kMaxDelta = core::Fixed64::from_int(court::kMaxFavorX100 / 100);
    const auto delta = core::clamp(fixed_from_word(effect_arg(args, 0)), -kMaxDelta, kMaxDelta);
    constexpr auto kMinService = std::int32_t{std::numeric_limits<std::int8_t>::min()};
    constexpr auto kMaxService = std::int32_t{std::numeric_limits<std::int8_t>::max()};
    const auto service = std::clamp(int_from_word(effect_arg(args, 1)), kMinService, kMaxService);
    out.push_back({{},
                   cmd::AdjustFavor{dynasty,
                                    static_cast<std::int32_t>((delta * 100).to_int()),
                                    static_cast<std::int8_t>(service)}});
    return EffectStatus::Issued;
}

EffectStatus adjust_servant_loyalty_effect(const World& world,
                                           Scope target,
                                           std::span<const Word> args,
                                           std::vector<Command>& out) {
    const DynastyId house(target.id);
    if (target.kind != ScopeKind::Dynasty || !world.exists(house))
        return EffectStatus::BadScope;
    if (args.size() != 2)
        return EffectStatus::BadArgument;
    const auto index = int_from_word(args[0]);
    if (index < 0 || index >= court::kLastServantRole || args[0] != word_from_int(index))
        return EffectStatus::BadArgument;
    // Enum indices are zero-based; stable servant role slots start at one.
    const auto role = static_cast<court::ServantRole>(index + 1);
    const auto servant = court::servant_in_role(world, house, role);
    if (!servant)
        return EffectStatus::BadArgument;
    constexpr auto kMin = std::int32_t{std::numeric_limits<std::int16_t>::min()};
    constexpr auto kMax = std::int32_t{std::numeric_limits<std::int16_t>::max()};
    const auto delta = static_cast<std::int16_t>(std::clamp(int_from_word(args[1]), kMin, kMax));
    out.push_back({{}, cmd::AdjustServantLoyalty{servant->id, delta, 14404}});
    return EffectStatus::Issued;
}

}  // namespace pat::sim::events
