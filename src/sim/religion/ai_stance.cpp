#include "pat/sim/religion/ai_stance.hpp"

#include "pat/sim/ai/faith_view.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>

namespace pat::sim::religion {

StanceEvaluation evaluate_stance(const ReligionRules& rules,
                                 const DynastyFaithRow& row,
                                 Date today,
                                 StanceInputs inputs,
                                 std::int32_t faith_bias_pm) {
    StanceEvaluation result;
    const auto zeal = std::clamp(inputs.zeal, -100, 100);
    const auto grievance =
        static_cast<std::int32_t>(
            static_cast<std::int64_t>(std::max(0, rules.ai_grievance_pivot * 100 - inputs.court_favor_x100)) *
            rules.ai_grievance_pm / 100000) +
        (inputs.disgraced ? rules.ai_disgrace : 0);
    const auto estates = inputs.estates_pm / rules.ai_estates_divisor;
    const auto pressure = static_cast<std::int32_t>(static_cast<std::int64_t>(inputs.emperor_authority_x100) *
                                                    rules.ai_pressure_emperor_pm / 100000) +
                          (inputs.policy == ChurchPolicy::Persecution ? rules.ai_pressure_persecution : 0);
    result.utility = zeal + grievance + estates - pressure - rules.ai_cost;
    result.threshold =
        row.stance == FaithStance::Support
            ? static_cast<std::int32_t>(static_cast<std::int64_t>(rules.ai_threshold) * faith_bias_pm / 1000)
            : rules.ai_threshold;
    result.breakdown.begin(21700, economy::Unit::Score, result.utility);
    result.breakdown.add_term(economy::kRootNode, 21701, zeal);
    result.breakdown.add_term(economy::kRootNode, 21702, grievance);
    result.breakdown.add_term(economy::kRootNode, 21703, estates);
    result.breakdown.add_term(economy::kRootNode, 21704, -pressure);
    result.breakdown.add_term(economy::kRootNode, 21705, -rules.ai_cost);
    // The threshold is metadata, not an additive component of U.
    result.breakdown.add_term(economy::kRootNode, 21706, 0, result.threshold * 1000);
    if (row.pending_target != 0) {
        result.reason = 408;
    } else if (today < row.cooldown_until || today < row.locked_until) {
        result.reason = 403;
    } else if (row.stance == FaithStance::Support && result.utility >= result.threshold) {
        result.target = FaithStance::Schism;
        result.reason = 401;
    } else if (row.stance == FaithStance::Schism && result.utility <= -result.threshold) {
        result.target = FaithStance::Support;
        result.reason = 402;
    }
    return result;
}

bool stance_decision_slot(DynastyId house, Date today, const ReligionRules& rules) {
    const auto period = static_cast<std::uint32_t>(rules.ai_period_months);
    const auto month = static_cast<std::uint32_t>((today.year() - Date::kEpochYear) * 12 + today.month());
    return house.valid() && is_monthly_slot(house.value(), today) && month % period == house.value() % period;
}

void ai_stance(World& world, TickContext& context, const ReligionRules& rules) {
    if (!world.religion_enabled() || !context.content)
        return;
    const auto& policies = ai::rules_or_default(context.content->ai);
    const auto day = world.today().day();
    if (day > 28)
        return;
    const auto count = static_cast<std::uint32_t>(world.dynasties().size());
    for (auto index = static_cast<std::uint32_t>(day - 1); index < count; index += 28U) {
        const DynastyId house(index);
        if (world.dynasty_extinct(house))
            continue;
        if (game::is_player(world, house) || is_ai_managed(world, house) ||
            !is_monthly_slot(house.value(), world.today()))
            continue;
        const ai::AiView view(world, house, policies, nullptr, nullptr, context.content);
        // The council donation uses the first monthly slot after convening, independently of
        // the six-month stance cadence. Command validation owns payment and cooldown rules.
        if (const auto donation = view.faith_council_donation())
            context.emit({house, *donation});
        if (!stance_decision_slot(house, world.today(), rules))
            continue;
        const auto choice = view.faith_stance(1000);
        if (!choice)
            continue;
        if (choice->evaluation.target && choice->order)
            context.emit({house, *choice->order});
    }
}
}  // namespace pat::sim::religion
