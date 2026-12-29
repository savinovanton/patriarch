#include "pat/sim/ai/economy_view.hpp"
#include "pat/sim/ai/view.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/recruits.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace pat::sim::ai {
namespace {
using core::Fixed32;
using economy::Kopecks;

struct Holding {
    ProvinceId province;
    economy::PolicyForecast current;
    economy::RecruitInput recruits;
};

bool improves(const economy::PolicyForecast& next, const economy::PolicyForecast& current) {
    return next.unrest < current.unrest || next.target < current.target;
}

bool safe(const economy::PolicyForecast& next, const economy::PolicyForecast& current, Fixed32 riot) {
    return next.applies && ((next.unrest < riot && next.target < riot) ||
                            (next.unrest <= current.unrest && next.target <= current.target));
}
}  // namespace

void AiView::append_estate_policies(std::vector<EstateChoice>& out, const GoalFacts& facts) const {
    const auto& economy = *content_->economy;
    const auto tax = economy::dynasty_tax_level(world_, economy, viewer_);
    const auto recruit = economy::dynasty_recruit_level(world_, economy, viewer_);
    const auto calm = Fixed32::from_int(economy.unrest.calm_below);
    const auto riot = Fixed32::from_int(economy.unrest.riot_from);
    const auto key = object_key(ObjKind::Dynasty, viewer_.value());
    std::vector<Holding> holdings;
    bool calm_everywhere = true;
    bool threatened = false;
    std::int32_t pressure_raw = 0;
    // The policy comparison needs gross potential: quota allocation is assessed for the whole house.
    // Inputs and cap calculations are the same ones used by the E9 province system.
    for (const auto province : world_.provinces_of(viewer_)) {
        const auto current = economy::forecast_policy(world_, economy, province, tax, recruit);
        if (!current.applies)
            continue;
        const auto unrest = world_.economy().provinces.unrest[province.index()];
        calm_everywhere &= unrest < calm && current.unrest < calm && current.target < calm;
        threatened |= unrest >= riot || current.unrest >= riot || current.target >= riot;
        pressure_raw = std::max({pressure_raw, unrest.raw(), current.unrest.raw(), current.target.raw()});
        const auto inputs = economy::gross_recruit_input(world_, economy, province);
        holdings.push_back({province, current, inputs});
    }
    if (holdings.empty())
        return;

    const auto reserve =
        economy::saturating_mul(std::max<Kopecks>(0, facts.monthly_cost), rules_.goals.reserve_months);
    std::optional<std::uint8_t> proposed_tax;
    if (threatened && tax > 0) {
        proposed_tax = static_cast<std::uint8_t>(tax - 1);
    } else if (facts.treasury < reserve && calm_everywhere && tax + 1 < economy.tax.level_count) {
        proposed_tax = static_cast<std::uint8_t>(tax + 1);
    }
    if (proposed_tax) {
        Kopecks gain = 0;
        bool permitted = true;
        bool relief = false;
        for (const auto& holding : holdings) {
            const auto next =
                economy::forecast_policy(world_, economy, holding.province, *proposed_tax, recruit);
            permitted &= safe(next, holding.current, riot);
            relief |= improves(next, holding.current);
            gain = economy::saturating_add(
                gain, economy::saturating_sub(next.owner_tax_kop, holding.current.owner_tax_kop));
        }
        if (permitted && ((*proposed_tax < tax && relief) || (*proposed_tax > tax && gain > 0))) {
            auto choice = estimate_estate(rules_,
                                          *proposed_tax < tax ? GoalKind::KeepOrder : GoalKind::GrowWealth,
                                          cmd::SetTaxPolicy{viewer_, *proposed_tax},
                                          key,
                                          1,
                                          gain);
            if (*proposed_tax < tax) {
                choice.pressure_pm = static_cast<std::int32_t>(
                    std::clamp<std::int64_t>(economy::saturating_mul(pressure_raw, rules_.goals.unrest_mult) /
                                                 Fixed32::from_int(1).raw(),
                                             0,
                                             economy::kPermilleOne));
            }
            out.push_back(std::move(choice));
        }
    }

    const auto quotas = economy::active_recruit_quotas(world_);
    const auto quota = quotas.find(viewer_);
    if (quota == quotas.end())
        return;
    const auto missing =
        economy::saturating_sub(quota->second, world_.economy().dynasties.manpower_reserve[viewer_.index()]);
    if (missing <= 0)
        return;

    std::int64_t current_cap = 0;
    for (const auto& holding : holdings)
        current_cap =
            economy::saturating_add(current_cap, economy::compute_recruit_cap(economy, holding.recruits));
    const auto normal = static_cast<std::uint8_t>(economy.recruit.default_level);
    std::optional<std::uint8_t> selected;
    std::int64_t best_cap = current_cap;
    for (std::int32_t level = normal; level < economy.recruit.level_count; ++level) {
        const auto candidate = static_cast<std::uint8_t>(level);
        std::int64_t cap = 0;
        bool permitted = true;
        bool changed = false;
        for (const auto& holding : holdings) {
            const auto next = economy::forecast_policy(world_, economy, holding.province, tax, candidate);
            permitted &= safe(next, holding.current, riot);
            // Existing unrest also vetoes an increased recruit burden before the next mood step.
            if (next.recruit > holding.current.recruit &&
                world_.economy().provinces.unrest[holding.province.index()] >= riot)
                permitted = false;
            changed |= next.recruit != holding.current.recruit;
            auto inputs = holding.recruits;
            inputs.level = next.recruit;
            cap = economy::saturating_add(cap, economy::compute_recruit_cap(economy, inputs));
        }
        if (!permitted)
            continue;
        if (cap >= missing) {
            if ((candidate == normal && recruit > normal) || current_cap < missing) {
                selected = changed && candidate != recruit ? std::optional(candidate) : std::nullopt;
            }
            break;
        }
        if (current_cap < missing && cap > best_cap && changed) {
            best_cap = cap;
            selected = candidate;
        }
    }
    if (selected) {
        auto choice =
            estimate_estate(rules_, GoalKind::KeepOrder, cmd::SetRecruitPolicy{viewer_, *selected}, key, 1);
        choice.pressure_pm = static_cast<std::int32_t>(
            economy::checked_mul_div(missing, economy::kPermilleOne, quota->second).value_or(0));
        out.push_back(std::move(choice));
    }
}
}  // namespace pat::sim::ai
