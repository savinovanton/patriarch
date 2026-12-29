#include "advisor_muster.hpp"

#include "pat/sim/army/march_forecast.hpp"
#include "pat/sim/army/supply.hpp"
#include "pat/sim/army/upkeep_cost.hpp"
#include "pat/sim/visibility.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>

namespace pat::sim::army::advisor {
namespace {

// New front troops must retain their contingent size until the first weekly dispatch.
// Integrate constant daily changes between month boundaries, using supply_step itself
// for both endpoints. No world state, future population changes or random draws are used.
bool supplied_until_front(const World& world,
                          const ArmyRules& rules,
                          const Routes& routes,
                          Army trained,
                          std::int32_t training_days) {
    auto date = world.today() + 1;
    auto dispatch = date + training_days + 1;                    // Ready receipt applies one day later.
    dispatch += (7 - static_cast<int>(dispatch.weekday())) % 7;  // Crown's weekly slot.
    if (!is_sane_date(dispatch))
        return false;
    trained.morale_x100 = 8000;
    // The projected recruit is not in the world's provincial index yet.
    trained.pos_kind = PosKind::None;
    while (date <= dispatch) {
        const auto end = std::min(date.first_of_next_month(), dispatch + 1);
        const auto days = end - date;
        const auto pool = arrival_supply(world, rules, routes, trained, trained.province, date);
        const auto first = supply_step(rules, pool, trained);
        if (army_size(first.losses))
            return false;
        const auto advance = [&](std::int32_t before, std::int32_t after) {
            return static_cast<std::int32_t>(std::clamp<std::int64_t>(
                before + std::int64_t{after - before} * (days - 1), 0, kMaxMoraleX100));
        };
        trained.supply_x100 = advance(trained.supply_x100, first.supply_x100);
        trained.morale_x100 = advance(trained.morale_x100, first.morale_x100);
        const auto last = supply_step(rules, pool, trained);
        if (army_size(last.losses))
            return false;
        trained.supply_x100 = last.supply_x100;
        trained.morale_x100 = last.morale_x100;
        date = end;
    }
    return true;
}

std::optional<cmd::RaiseArmy> crown_muster(const World& world,
                                           const CommandContent& content,
                                           std::uint64_t minimum,
                                           std::optional<ProvinceId> target) {
    if (!world.dynasty_mode() || !world.army_enabled() || !world.economy_present() || !content.army_routes ||
        (target && !world.exists(*target)))
        return std::nullopt;
    const auto& rules = rules_or_defaults(content.army);
    const Owner crown{OwnerKind::Crown, {}};
    if (world.manpower(crown) < 1000 || minimum == 0 || minimum > world.manpower(crown) ||
        minimum > std::numeric_limits<std::uint32_t>::max())
        return std::nullopt;
    for (const auto& army : world.army().armies) {
        if (army.owner_kind == OwnerKind::Crown && army.tag == ArmyTag::Regular &&
            (army.flags & kArmyTraining))
            return std::nullopt;
    }

    const auto account = economy::AccountRef::crown();
    const auto treasury = world.treasury(account);
    const auto existing_upkeep = account_upkeep(world, rules, account);
    std::optional<cmd::RaiseArmy> best;
    std::int32_t best_days = std::numeric_limits<std::int32_t>::max();
    for (std::size_t p = 0; p < world.provinces().size(); ++p) {
        const ProvinceId province(static_cast<std::uint32_t>(p));
        if (!owns_army_province(world, crown, province))
            continue;
        const cmd::RaiseArmy raise{OwnerKind::Crown,
                                   {},
                                   province,
                                   ArmyTag::Regular,
                                   {static_cast<std::uint32_t>(minimum), 0, 0, 0},
                                   {},
                                   0};
        if (!check_raise(world, rules, content.court, {}, raise).empty())
            continue;
        const auto plan = plan_raise(world, rules, raise);
        Army trained;
        trained.owner_kind = OwnerKind::Crown;
        trained.tag = ArmyTag::Regular;
        trained.pos_kind = PosKind::InProvince;
        trained.province = trained.home = province;
        trained.comp = plan.comp;
        trained.quality = static_cast<std::uint8_t>(rules.muster_quality_trained);
        trained.supply_x100 = kMaxMoraleX100;
        trained.raised_on = world.today();
        if (!target && !supplied_until_front(world, rules, *content.army_routes, trained, plan.training_days))
            continue;
        const auto new_upkeep = army_upkeep(rules, trained);
        if (plan.equipment_kop < 0 || treasury < plan.equipment_kop || existing_upkeep < 0 || new_upkeep < 0)
            continue;
        // Divide the available balance before adding/multiplying costs, so even
        // saturated upkeep values cannot wrap into an affordable proposal.
        const auto monthly_budget = (treasury - plan.equipment_kop) / 2;
        if (existing_upkeep > monthly_budget || new_upkeep > monthly_budget - existing_upkeep)
            continue;
        // Front assignment is abstract; uprising relief must also be able to march there.
        std::int32_t days = 0;
        if (target) {
            const auto forecast = march_forecast(
                world, rules, *content.army_routes, trained, *target, world.today() + 1 + plan.training_days);
            if (!forecast)
                continue;
            days = forecast->days;
        }
        if (!best || std::pair{days, province} < std::pair{best_days, best->province}) {
            best = raise;
            best_days = days;
        }
    }
    return best;
}
}  // namespace

std::optional<cmd::RaiseArmy>
crown_reinforcement(const World& world, const CommandContent& content, ProvinceId visible_target) {
    return crown_muster(
        world, content, minimum_army_size(rules_or_defaults(content.army), ArmyTag::Regular), visible_target);
}

std::optional<cmd::RaiseArmy> crown_front_replacement(const World& world, const CommandContent& content) {
    const auto& rules = rules_or_defaults(content.army);
    return crown_muster(
        world,
        content,
        std::max<std::uint64_t>(minimum_army_size(rules, ArmyTag::Regular), rules.front_call_min_size),
        std::nullopt);
}

}  // namespace pat::sim::army::advisor
