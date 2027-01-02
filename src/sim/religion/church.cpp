#include "pat/sim/religion/church.hpp"

#include "pat/sim/date.hpp"
#include "pat/sim/economy/administrator.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/religion/council.hpp"
#include "pat/sim/system.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <numeric>
#include <variant>

namespace pat::sim::religion {
namespace {

constexpr std::int32_t kPoint = 100;
constexpr std::int32_t kMaxMetric = 100 * kPoint;

constexpr std::uint16_t kTargets = 21400;
constexpr std::uint16_t kAgenda = 21410;
constexpr std::uint16_t kPolicy = 21420;

constexpr std::size_t agenda_index(ChurchAgenda agenda) {
    return static_cast<std::size_t>(agenda) - 1;
}

std::int32_t scale_pm(std::int32_t value, std::int32_t weight) {
    return static_cast<std::int32_t>(economy::mul_permille(value, weight));
}

std::int32_t advance_metric(std::int32_t current, std::int32_t target, std::int32_t inertia) {
    // approach works on raw units, which for Church indicators are hundredths of a point.
    using core::Fixed32;
    const auto next = economy::approach(Fixed32::from_raw(current), Fixed32::from_raw(target), inertia);
    return std::clamp(next.raw(), 0, kMaxMetric);
}

void explain_values(economy::Breakdown* out, std::uint16_t code, const std::array<std::int32_t, 3>& values) {
    if (out == nullptr)
        return;

    out->begin(code, economy::Unit::Hundredths, std::accumulate(values.begin(), values.end(), 0));
    for (std::size_t i = 0; i < values.size(); ++i)
        out->add_term(economy::kRootNode, static_cast<std::uint16_t>(code + 1 + i), values[i]);
}

ChurchMonthlyInputs monthly_inputs(const World& world, const ReligionRules& rules) {
    const auto& religion = world.religion();
    const auto& realm = world.crisis().realm;
    ChurchMonthlyInputs inputs;
    if (realm.enabled) {
        inputs.emperor_authority_x100 = realm.authority_x100;
        inputs.crisis_phase = realm.phase;
    }
    inputs.ob_avg_pm = religion.meta.ob_avg_pm;
    for (const auto& house : religion.dynasties) {
        if (inputs.schism_houses == rules.agenda_suppress_house_cap)
            break;
        if (house.stance == FaithStance::Schism)
            ++inputs.schism_houses;
    }
    return inputs;
}

bool restore_available(const ChurchState& church) {
    return church.head_form == HeadForm::Locum;
}

ChurchAgenda best_agenda(const ChurchState& church, const std::array<std::int32_t, 3>& utilities) {
    const auto first = utilities.begin() + (restore_available(church) ? 0 : 1);
    const auto best = std::max_element(first, utilities.end());
    return static_cast<ChurchAgenda>(best - utilities.begin() + 1);
}

std::array<std::int32_t, 3>
agenda_utilities(const ChurchState& church, const ReligionRules& rules, ChurchMonthlyInputs inputs) {
    const auto authority = church.authority_x100 - rules.agenda_authority_pivot * kPoint;
    const auto unity = church.unity_x100 - rules.agenda_unity_pivot * kPoint;
    const auto dependence = church.dependence_x100 - rules.agenda_dependence_pivot * kPoint;
    const auto restore = restore_available(church)
                             ? rules.agenda_restore_base * kPoint +
                                   scale_pm(authority, rules.agenda_restore_authority_pm) +
                                   scale_pm(unity, rules.agenda_restore_unity_pm) +
                                   scale_pm(dependence, rules.agenda_restore_dependence_pm)
                             : 0;
    const auto resist = scale_pm(church.dependence_x100 - rules.agenda_resist_pivot * kPoint,
                                 rules.agenda_resist_dependence_pm) +
                        (church.head_form == HeadForm::Synod ? rules.agenda_resist_synod * kPoint : 0);
    const auto suppress = scale_pm(inputs.ob_avg_pm * kPoint, rules.agenda_suppress_ob_pm) +
                          std::min(inputs.schism_houses, rules.agenda_suppress_house_cap) *
                              rules.agenda_suppress_per_house * kPoint +
                          scale_pm(authority, rules.agenda_suppress_authority_pm) +
                          scale_pm(dependence, rules.agenda_suppress_dependence_pm);
    return {restore, resist, suppress};
}

ChurchPolicy
policy_target(const ChurchState& church, const ReligionRules& rules, ChurchAgenda agenda, bool crisis) {
    if (crisis || church.authority_x100 < rules.policy_tolerance_authority_below * kPoint)
        return ChurchPolicy::Tolerance;
    if (agenda == ChurchAgenda::SuppressSchism &&
        church.authority_x100 >= rules.policy_persecution_authority_min * kPoint &&
        church.dependence_x100 >= rules.policy_persecution_dependence_min * kPoint)
        return ChurchPolicy::Persecution;
    return ChurchPolicy::Normal;
}

}  // namespace

ChurchAgenda agenda_after_council(const World& world, const ChurchState& church, const ReligionRules& rules) {
    return best_agenda(church, agenda_utilities(church, rules, monthly_inputs(world, rules)));
}

bool agenda_unlocked(const ChurchState& church, const ReligionRules& rules, Date apply_on) {
    return (church.agenda == ChurchAgenda::RestorePatriarchate && !restore_available(church)) ||
           church.agenda_since == kNoDate ||
           apply_on >= date_plus_months(church.agenda_since, rules.agenda_min_months);
}

bool policy_unlocked(const ChurchState& church,
                     const ReligionRules& rules,
                     std::uint8_t crisis_phase,
                     Date apply_on) {
    return apply_on >= church.policy_locked_until ||
           (crisis_phase >= rules.church_crisis_phase && rules.policy_crisis_overrides_lock);
}

ChurchMonthlyPlan plan_church_monthly(const ChurchState& church,
                                      const ReligionRules& rules,
                                      ChurchMonthlyInputs inputs,
                                      Date apply_on,
                                      economy::Breakdown* targets,
                                      economy::Breakdown* agenda,
                                      economy::Breakdown* policy) {
    const auto& head = rules.heads[static_cast<std::size_t>(church.head_form) - 1];
    const bool crisis = inputs.crisis_phase >= rules.church_crisis_phase;
    const std::array target_values = {
        (rules.targets_authority_base + head.authority) * kPoint +
            scale_pm(church.unity_x100, rules.targets_authority_unity_pm) +
            scale_pm(church.dependence_x100, rules.targets_authority_dependence_pm),
        (rules.targets_unity_base + head.unity) * kPoint +
            scale_pm(inputs.ob_avg_pm * kPoint, rules.targets_unity_ob_k),
        (rules.targets_dependence_base + head.dependence + (crisis ? rules.targets_dependence_crisis : 0)) *
                kPoint +
            scale_pm(inputs.emperor_authority_x100 - rules.targets_dependence_emperor_pivot * kPoint,
                     rules.targets_dependence_emperor_pm),
    };
    explain_values(targets, kTargets, target_values);

    const auto utilities = agenda_utilities(church, rules, inputs);
    explain_values(agenda, kAgenda, utilities);
    const auto best = best_agenda(church, utilities);
    auto next_agenda = church.agenda;
    const bool current_eligible =
        church.agenda != ChurchAgenda::RestorePatriarchate || restore_available(church);
    const auto improvement = utilities[agenda_index(best)] - utilities[agenda_index(church.agenda)];
    if ((!current_eligible || improvement >= rules.agenda_hold_bonus * kPoint) &&
        agenda_unlocked(church, rules, apply_on)) {
        next_agenda = best;
    }

    const auto desired_policy = policy_target(church, rules, next_agenda, crisis);
    if (policy != nullptr)
        policy->begin(kPolicy, economy::Unit::Score, static_cast<std::uint8_t>(desired_policy));
    return {
        advance_metric(church.authority_x100, target_values[0], rules.church_inertia_pm),
        advance_metric(church.unity_x100, target_values[1], rules.church_inertia_pm),
        advance_metric(church.dependence_x100, target_values[2], rules.church_inertia_pm),
        std::max(0, church.veto_heat_x100 - rules.conflict_veto_decay * kPoint),
        next_agenda,
        policy_unlocked(church, rules, inputs.crisis_phase, apply_on) ? desired_policy : church.policy,
    };
}

std::uint16_t persecuted_share_pm(const ProvinceFaithRow& row,
                                  const std::array<std::uint8_t, kMaxFaiths + 1>& status) {
    std::uint16_t share = 0;
    for (std::size_t slot = 0; slot < row.faith.size(); ++slot) {
        const auto faith = row.faith[slot];
        if (faith != kEmptyFaith && faith < status.size() &&
            status[faith] == static_cast<std::uint8_t>(FaithStatus::Persecuted))
            share += row.share_pm[slot];
    }
    return share;
}

std::uint16_t persecuted_share_pm(const World& world, const ReligionRules& rules) {
    if (!world.religion_enabled())
        return 0;

    std::array<std::uint8_t, kMaxFaiths + 1> status{};
    for (const auto& faith : rules.faiths)
        status[faith.id] = static_cast<std::uint8_t>(faith.status);

    const auto& religion = world.religion();
    const auto default_share =
        status[religion.meta.default_faith] == static_cast<std::uint8_t>(FaithStatus::Persecuted)
            ? economy::kPermilleOne
            : 0;
    const bool population_weighted = world.economy_present();
    auto row = religion.provinces.begin();
    std::uint64_t total = 0;
    std::uint64_t weighted = 0;
    for (std::size_t i = 0; i < world.provinces().size(); ++i) {
        const ProvinceId province(static_cast<std::uint32_t>(i));
        const auto weight = population_weighted ? world.population_persons(province) : 1;
        auto share = default_share;
        if (row != religion.provinces.end() && row->province == province) {
            share = persecuted_share_pm(*row, status);
            ++row;
        }
        total += weight;
        weighted += weight * static_cast<std::uint64_t>(share);
    }
    return static_cast<std::uint16_t>(total == 0 ? 0 : weighted / total);
}

std::int32_t church_conflict_x100(const ChurchState& church,
                                  const ReligionRules& rules,
                                  std::uint16_t ob_avg_pm,
                                  economy::Breakdown* explain) {
    constexpr std::uint16_t code = 21900;
    const std::array terms{
        scale_pm(std::max(0, church.dependence_x100 - rules.conflict_dependence_pivot * kPoint),
                 rules.conflict_dependence_pm),
        church.policy == ChurchPolicy::Persecution ? rules.conflict_persecution * kPoint : 0,
        ob_avg_pm * kPoint / rules.conflict_ob_divisor,
        church.veto_heat_x100,
    };
    const auto sum = std::accumulate(terms.begin(), terms.end(), 0);
    const auto conflict = std::clamp(sum, 0, kMaxMetric);
    if (explain != nullptr) {
        explain->begin(code, economy::Unit::Hundredths, conflict);
        for (std::size_t i = 0; i < terms.size(); ++i) {
            explain->add_term(economy::kRootNode, static_cast<std::uint16_t>(code + 1 + i), terms[i]);
        }
        if (conflict != sum) {
            explain->add_step(economy::kRootNode, code + 5, sum, conflict);
        }
    }
    return conflict;
}

void church_monthly(const World& world, TickContext& context, const ReligionRules& rules) {
    if (!world.religion_enabled())
        return;

    const auto& religion = world.religion();
    const auto& church = religion.church;
    const auto inputs = monthly_inputs(world, rules);
    const auto plan = plan_church_monthly(church, rules, inputs, context.date + 1);
    const auto ob_avg_pm = persecuted_share_pm(world, rules);
    const auto pressure = council_pressure(church, rules, inputs.emperor_authority_x100);

    if (plan.authority_x100 != church.authority_x100 || plan.unity_x100 != church.unity_x100 ||
        plan.dependence_x100 != church.dependence_x100 || plan.veto_heat_x100 != church.veto_heat_x100 ||
        plan.agenda != church.agenda || ob_avg_pm != religion.meta.ob_avg_pm ||
        pressure.form != church.council_form || pressure.pressure_x100 != church.council_pressure_x100) {
        cmd::AdjustChurchState next;
        next.authority_x100 = plan.authority_x100;
        next.unity_x100 = plan.unity_x100;
        next.dependence_x100 = plan.dependence_x100;
        next.agenda = static_cast<std::uint8_t>(plan.agenda);
        next.veto_heat_x100 = plan.veto_heat_x100;
        next.ob_avg_pm = ob_avg_pm;
        next.council_form = static_cast<std::uint8_t>(pressure.form);
        next.council_pressure_x100 = pressure.pressure_x100;
        context.emit(Command{{}, next});
    }
    if (plan.policy != church.policy) {
        context.emit(Command{{},
                             cmd::SetChurchPolicy{static_cast<std::uint8_t>(plan.policy),
                                                  static_cast<std::uint8_t>(rules.policy_lock_months),
                                                  static_cast<std::uint16_t>(ReligionReason::Drift)}});
    }
    if (world.crisis().realm.enabled) {
        // Sample confirmed Church indicators and the current population; the plans above have not applied.
        const auto conflict = church_conflict_x100(church, rules, ob_avg_pm);
        if (conflict != church.conflict_sent_x100) {
            // Both systems run on day 1 and apply their results on day 2. Let E12 settle its
            // component against the accepted input even when its system ran first.
            const auto recalculation = std::ranges::find_if(context.emitted, [&](const Command& pending) {
                const auto* state = std::get_if<cmd::SetRealmState>(&pending.payload);
                return state != nullptr && state->kind != cmd::SetRealmState::kIllness &&
                       state->last_calc == context.date;
            });
            context.emitted.insert(recalculation, Command{{}, cmd::SetRealmInput{2, 1, conflict}});
        }
    }
    convene_council(world, context, rules, pressure);
}

}  // namespace pat::sim::religion
