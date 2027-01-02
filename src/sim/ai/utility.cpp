#include "pat/sim/ai/utility.hpp"

#include "pat/core/fixed.hpp"
#include "pat/core/hash_stream.hpp"
#include "pat/sim/command.hpp"

#include <algorithm>
#include <tuple>

namespace pat::sim::ai {
namespace {
std::int32_t scaled(std::int64_t value) noexcept {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, 0, 1000));
}
std::int32_t bounded(std::int64_t value) noexcept {
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(value, -kMaxUtility, kMaxUtility));
}
const DifficultyRules& difficulty(const DecisionRules& input) noexcept {
    return input.rules.difficulty[static_cast<std::size_t>(input.difficulty) - 1];
}
const ArchetypeRules& personality(const DecisionRules& input) noexcept {
    return input.rules.archetypes[static_cast<std::size_t>(input.archetype) - 1];
}

/// Keep the exact integer deltas in presentation order. Asking for an explanation never changes a score.
class Steps {
public:
    Steps(economy::Breakdown* output, std::uint16_t root, std::uint16_t base, std::int32_t value)
        : out_(output), value_(value) {
        if (out_) {
            out_->begin(root, economy::Unit::Score, value);
            out_->add_term(economy::kRootNode, base, value);
        }
    }
    void multiply(std::uint16_t code, std::int32_t factor) noexcept {
        step(code, economy::mul_permille(value_, factor), factor);
    }
    void deduct(const GoalsRules& rules, ActionCost cost, std::uint16_t ap, std::uint16_t money) noexcept {
        step(ap, value_ - static_cast<std::int64_t>(cost.ap) * rules.ap_price);
        step(money,
             economy::saturating_sub(value_,
                                     std::max<economy::Kopecks>(0, cost.loss) / rules.money_price_kop));
    }
    [[nodiscard]] std::int32_t value() const noexcept { return value_; }

private:
    void step(std::uint16_t code, std::int64_t next, std::int32_t factor = 0) noexcept {
        const auto result = bounded(next);
        if (out_) {
            out_->add_step(economy::kRootNode, code, value_, result, factor);
            out_->set_total(result);
        }
        value_ = result;
    }
    economy::Breakdown* out_;
    std::int32_t value_;
};
}  // namespace

std::int32_t office_opportunity(const GoalsRules& rules, std::int32_t value) noexcept {
    return scaled(static_cast<std::int64_t>(rules.office_opportunity_mult) * value);
}

economy::Kopecks monthly_outflow(std::span<const economy::Kopecks> lines) noexcept {
    economy::Kopecks out = 0;
    for (const auto line : lines) {
        if (line < 0)
            out = economy::saturating_sub(out, line);
    }
    return out;
}

std::int32_t payback_opportunity(const GoalsRules& rules, std::int32_t months) noexcept {
    return months > 0 ? scaled(rules.payback_norm_months / months) : 0;
}

std::int32_t match_opportunity(const GoalsRules& rules, std::int32_t value) noexcept {
    return scaled(1000LL * value / rules.match_norm);
}

Factors factors(GoalKind goal, const GoalsRules& r, const GoalFacts& f) noexcept {
    switch (goal) {
        case GoalKind::GainOffice:
            return {scaled(r.office_base - static_cast<std::int64_t>(r.office_per_holding) * f.offices),
                    office_opportunity(r, f.best_office)};
        case GoalKind::SecureLine: {
            const auto heir = !f.heir_age                      ? r.heir_absent
                              : *f.heir_age < r.heir_adult_age ? r.heir_child
                                                               : r.heir_adult;
            const auto marriage = scaled(static_cast<std::int64_t>(r.marriage_per_adult) * f.free_adults);
            return {std::max(heir, marriage), f.family_order ? 1000 : match_opportunity(r, f.best_match)};
        }
        case GoalKind::GrowWealth: {
            const auto reserve =
                economy::saturating_mul(std::max<economy::Kopecks>(0, f.monthly_cost), r.reserve_months);
            std::int32_t need = f.treasury < 0 ? 1000 : 0;
            if (reserve > 0 && f.treasury < reserve) {
                const auto ratio =
                    economy::checked_mul_div(std::max<economy::Kopecks>(0, f.treasury), 1000, reserve);
                need = scaled(1000 - ratio.value_or(0));
            }
            return {need, payback_opportunity(r, f.payback_months), f.investment ? r.investment_need_min : 0};
        }
        case GoalKind::GainFavor:
            return {scaled((100LL * r.favor_target - f.favor_x100) * r.favor_mult / 100),
                    f.gift      ? r.favor_gift
                    : f.service ? r.favor_service
                                : 0};
        case GoalKind::ProtectSelf:
            return {std::max(f.faith_protection_need,
                             scaled(static_cast<std::int64_t>(r.suspicion_mult) * f.suspicion_x100 / 100 +
                                    static_cast<std::int64_t>(r.disgraced_need) * f.disgraced +
                                    r.denounced_need * f.denounced)),
                    (f.protection || f.gift || f.service) ? r.protection_available : r.protection_fallback};
        case GoalKind::PreparePlot: {
            const auto base = f.stance == crisis::Stance::Plotter       ? r.plotter_need
                              : f.stance == crisis::Stance::Opportunist ? r.opportunist_need
                                                                        : r.loyalist_need;
            const auto opportunity = f.phase == 0   ? r.plot_phase0
                                     : f.phase == 1 ? r.plot_phase1
                                                    : r.plot_phase2;
            return {scaled(base + r.own_claim_need * f.own_claim),
                    f.best_claim >= r.claim_strength_min ? opportunity : 0};
        }
        case GoalKind::KeepOrder: {
            const auto pressure = static_cast<std::int64_t>(f.max_unrest_raw) * r.unrest_mult /
                                  core::Fixed32::from_int(1).raw();
            const auto can_attack = f.militia || f.attack_pm >= r.attack_probability_min_pm;
            return {std::max(f.policy_pressure_pm, scaled(pressure + r.rebels_need * f.rebels)),
                    can_attack     ? r.army_opportunity
                    : f.tax_relief ? r.tax_opportunity
                                   : 0};
        }
    }
    return {};
}

std::int32_t keyed_noise(const DecisionRules& input, std::uint64_t key) noexcept {
    const auto amplitude = difficulty(input).noise_pm;
    core::HashStream h;
    h.u64(input.pass_seed);
    h.u64(key);
    const auto span = static_cast<std::uint64_t>(2 * amplitude + 1);
    return static_cast<std::int32_t>(h.value() % span) - amplitude;
}

Utility goal_utility(const DecisionRules& input,
                     GoalKind goal,
                     Factors values,
                     ActionCost cost,
                     std::int32_t bias_pm,
                     bool held,
                     economy::Breakdown* out) noexcept {
    const auto ordinary_base = scaled(values.need) * scaled(values.opportunity) / 1000;
    const auto base = std::max(ordinary_base, scaled(values.minimum_base));
    Steps steps(out, term::kUtility, term::kBase, base);
    const auto apply_adjustments = [&](Steps& value) {
        value.multiply(term::kArchetype, personality(input).weights[goal_index(goal)]);
        value.multiply(term::kDifficulty,
                       goal == GoalKind::PreparePlot ? difficulty(input).aggression_pm : 1000);
        value.multiply(term::kBias, 1000 + std::clamp(bias_pm, -kMaxBiasPm, kMaxBiasPm));
        value.deduct(input.rules.goals, cost, term::kAttention, term::kLoss);
    };
    apply_adjustments(steps);
    std::optional<std::int32_t> ordinary_net;
    if (base != ordinary_base) {
        Steps ordinary(nullptr, term::kUtility, term::kBase, ordinary_base);
        apply_adjustments(ordinary);
        ordinary_net = ordinary.value();
    }
    const auto net = steps.value();
    steps.multiply(term::kNoise, 1000 + keyed_noise(input, static_cast<std::uint8_t>(goal)));
    steps.multiply(term::kHold, held ? input.rules.hysteresis.hold_pm : 1000);
    return {net, steps.value(), ordinary_net};
}

std::int32_t candidate_score(const DecisionRules& input,
                             std::int32_t net,
                             const Candidate& candidate,
                             economy::Breakdown* out) noexcept {
    Steps steps(out, term::kCandidate, term::kDomain, scaled(candidate.domain_pm));
    steps.multiply(term::kGoal, bounded(candidate.goal_net.value_or(net)));
    // House agents price front service here; Crown dispatch does not use candidate scoring.
    // Apply eagerness before costs so it never discounts attention or payment.
    if (candidate.tag == static_cast<std::uint16_t>(CommandType::AssignToFront) &&
        personality(input).front_eagerness_pm != 1000)
        steps.multiply(term::kArchetype, personality(input).front_eagerness_pm);
    steps.multiply(term::kRisk, candidate.risk ? personality(input).risk_pm : 1000);
    steps.multiply(term::kPlayer, candidate.targets_player ? difficulty(input).player_bias_pm : 1000);
    steps.deduct(input.rules.goals, candidate.cost, term::kCandidateAp, term::kCandidateLoss);
    const auto key = candidate.object ^ (static_cast<std::uint64_t>(candidate.tag) << 48);
    steps.multiply(term::kCandidateNoise, 1000 + keyed_noise(input, key));
    return steps.value();
}

bool better_candidate(std::int32_t score,
                      std::uint64_t object,
                      std::uint16_t tag,
                      const Frame& incumbent) noexcept {
    if (score <= 0 || !object_key_well_formed(object)) {
        return false;
    }
    return incumbent.best_key == 0 || score > incumbent.best_score ||
           (score == incumbent.best_score &&
            std::tie(object, tag) < std::tie(incumbent.best_key, incumbent.best_tag));
}
}  // namespace pat::sim::ai
