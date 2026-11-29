#include "pat/sim/religion/rules.hpp"

#include "pat/core/hash_stream.hpp"
#include "pat/sim/rules_check.hpp"

#include <algorithm>
#include <format>
#include <span>
#include <utility>

namespace pat::sim::religion {
namespace {

void hash_text(core::HashStream& h, std::string_view text) noexcept {
    h.u32(static_cast<std::uint32_t>(text.size()));
    h.bytes(std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
}

}  // namespace

ReligionRules ReligionRules::defaults() {
    ReligionRules r;
    r.heads = {{{-10, -15, 10, 700}, {0, 0, -10, 1000}, {0, -10, 25, 850}}};
    r.outcomes = {{{10, 10, -10, 0}, {-5, -10, 15, 0}, {-5, -3, 0, 20}, {-3, 3, 0, 10}}};
    r.consent = {{{250, -10, 50, 8, 50, 150, 5, 50, 2, 200, 20, 950, false},
                  {800, 5, 50, -8, 60, -150, 0, 50, 1, 100, 20, 980, true}}};
    r.stance_costs = {{{0, -25, -40, -10, 2}, {20, -12, -20, -5, 1}}};
    r.groups = {{{2, {0, 0, 2}, false},
                 {8, {0, 0, -4}, false},
                 {5, {0, 2, 8}, true},
                 {6, {0, 2, 10}, true},
                 {4, {0, 2, 10}, true},
                 {0, {0, 0, 0}, false}}};
    r.faiths = {{"orthodox", 1, "orthodox", FaithStatus::Official, 0, {1000, 1000, 1000}, true},
                {"old_believers", 2, "orthodox", FaithStatus::Persecuted, 5, {1000, 1000, 2000}, true}};
    r.trait_hints = {{"devout", 10}, {"freethinker", -40}};
    return r;
}

const FaithDef* ReligionRules::find_faith(std::string_view key) const noexcept {
    const auto it = std::ranges::find(faiths, key, &FaithDef::key);
    return it != faiths.end() ? &*it : nullptr;
}

std::uint64_t ReligionRules::hash() const noexcept {
    core::HashStream h;
#define PAT_REL_HASH(prefix, path, name, def, lo, hi) h.i32(prefix##_##name);
    PAT_RELIGION_BALANCE_FIELDS(PAT_REL_HASH)
#undef PAT_REL_HASH
    h.boolean(policy_crisis_overrides_lock);
    for (const auto& head : heads) {
#define PAT_REL_HASH(name, lo, hi) h.i32(head.name);
        PAT_RELIGION_HEAD_FIELDS(PAT_REL_HASH)
#undef PAT_REL_HASH
    }
    for (const auto& outcome : outcomes) {
#define PAT_REL_HASH(name, lo, hi) h.i32(outcome.name);
        PAT_RELIGION_OUTCOME_FIELDS(PAT_REL_HASH)
#undef PAT_REL_HASH
    }
    for (const auto& rule : consent) {
#define PAT_REL_HASH(name, lo, hi) h.i32(rule.name);
        PAT_RELIGION_CONSENT_FIELDS(PAT_REL_HASH)
#undef PAT_REL_HASH
        h.boolean(rule.piety_one_sided);
    }
    for (const auto& cost : stance_costs) {
#define PAT_REL_HASH(name, lo, hi) h.i32(cost.name);
        PAT_RELIGION_STANCE_COST_FIELDS(PAT_REL_HASH)
#undef PAT_REL_HASH
        h.u8(cost.faith);
    }
    for (const auto& group : groups) {
        h.i32(group.mismatch);
        for (const auto weight : group.persecution)
            h.i32(weight);
        h.boolean(group.taxed);
    }
    h.u32(static_cast<std::uint32_t>(faiths.size()));
    for (const auto& faith : faiths) {
        hash_text(h, faith.key);
        h.u8(faith.id);
        hash_text(h, faith.family);
        h.u8(static_cast<std::uint8_t>(faith.status));
        h.i32(faith.cohesion);
        for (const auto factor : faith.tax_factor_pm)
            h.i32(factor);
        h.boolean(faith.mixed_marriage);
    }
    h.u32(static_cast<std::uint32_t>(trait_hints.size()));
    for (const auto& hint : trait_hints) {
        hash_text(h, hint.trait);
        h.i32(hint.faith_schism);
    }
    return h.value();
}

core::Result<void, ReligionRulesError> validate(const ReligionRules& r) {
    using E = ReligionRulesError;
    using namespace rules_check;
#define PAT_REL_CHECK(prefix, path, name, def, lo, hi)                                                       \
    PAT_RULES_CHECK(in_range<E>(path "." #name, r.prefix##_##name, lo, hi));
    PAT_RELIGION_BALANCE_FIELDS(PAT_REL_CHECK)
#undef PAT_REL_CHECK

    // Cross-field limits that the formulas rely on.
    if (r.favor_band_low >= r.favor_band_high)
        return fail<E>("favour bands must rise", "favor.band_high");
    if (r.favor_baseline_schism > r.favor_schism_cap)
        return fail<E>("schism baseline exceeds the schism cap", "favor.baseline_schism");
    if (r.shares_floor_pm >= r.shares_minority_pm)
        return fail<E>("community floor must be below the minority threshold", "shares.floor_pm");
    if (r.shares_minority_pm >= r.shares_dominance_pm)
        return fail<E>("minority threshold must be below the dominance line", "shares.minority_pm");
    if (r.effects_conflict_min > r.effects_conflict_max)
        return fail<E>("conflict minimum exceeds the maximum", "effects.conflict_max");
    if (r.council_lapse_days < r.council_duration_days)
        return fail<E>("a Council lapses only after its duration", "council.lapse_days");
    if (r.policy_persecution_authority_min < r.policy_tolerance_authority_below)
        return fail<E>("persecution needs at least the tolerance authority",
                       "church.policy.persecution_authority_min");

    for (std::size_t i = 0; i < r.heads.size(); ++i) {
        const auto prefix = std::format("heads.{}.", kHeadNames[i]);
#define PAT_REL_CHECK(name, lo, hi) PAT_RULES_CHECK(in_range<E>(prefix + #name, r.heads[i].name, lo, hi));
        PAT_RELIGION_HEAD_FIELDS(PAT_REL_CHECK)
#undef PAT_REL_CHECK
    }
    for (std::size_t i = 0; i < r.outcomes.size(); ++i) {
        const auto prefix = std::format("council.outcomes.{}.", kOutcomeNames[i]);
#define PAT_REL_CHECK(name, lo, hi) PAT_RULES_CHECK(in_range<E>(prefix + #name, r.outcomes[i].name, lo, hi));
        PAT_RELIGION_OUTCOME_FIELDS(PAT_REL_CHECK)
#undef PAT_REL_CHECK
    }
    for (std::size_t i = 0; i < r.consent.size(); ++i) {
        const auto prefix = std::format("emperor_consent.{}.", kConsentNames[i]);
        const auto& c = r.consent[i];
#define PAT_REL_CHECK(name, lo, hi) PAT_RULES_CHECK(in_range<E>(prefix + #name, c.name, lo, hi));
        PAT_RELIGION_CONSENT_FIELDS(PAT_REL_CHECK)
#undef PAT_REL_CHECK
        if (c.min_pm > c.max_pm)
            return fail<E>("consent minimum exceeds the maximum", prefix + "max_pm");
    }
    for (std::size_t i = 0; i < r.groups.size(); ++i) {
        const auto prefix = std::format("effects.{}.", economy::kGroupNames[i]);
        PAT_RULES_CHECK(in_range<E>(prefix + "mismatch", r.groups[i].mismatch, -100, 100));
        for (const auto weight : r.groups[i].persecution)
            PAT_RULES_CHECK(in_range<E>(prefix + "persecution", weight, -100, 100));
    }

    // Faiths: a dense stable registry with exactly one official faith.
    if (r.faiths.empty() || std::cmp_greater(r.faiths.size(), r.limits_faiths_max))
        return fail<E>(std::format("{} faiths do not fit 1...{}", r.faiths.size(), r.limits_faiths_max),
                       "limits.faiths_max");
    const FaithDef* official = nullptr;
    for (std::size_t i = 0; i < r.faiths.size(); ++i) {
        const auto& f = r.faiths[i];
        const auto prefix = std::format("faiths.{}.", f.key);
        if (static_cast<std::size_t>(f.id) != i + 1)
            return fail<E>(std::format("faith IDs must be 1...{} without gaps", r.faiths.size()),
                           prefix + "id");
        if (f.family.empty())
            return fail<E>("faith needs a family", prefix + "family");
        PAT_RULES_CHECK(in_range<E>(prefix + "cohesion", f.cohesion, -30, 30));
        for (const auto factor : f.tax_factor_pm)
            PAT_RULES_CHECK(in_range<E>(prefix + "tax_factor_pm", factor, 0, 5000));
        if (f.status == FaithStatus::Official) {
            if (official != nullptr)
                return fail<E>("only one faith can be official", prefix + "status");
            official = &f;
        }
    }
    if (official == nullptr)
        return fail<E>("one faith must be official", std::format("faiths.{}.status", r.faiths.front().key));

    // Stance prices: support returns to the official faith, schism leads to a persecuted faith of its family.
    for (std::size_t i = 0; i < r.stance_costs.size(); ++i) {
        const auto prefix = std::format("stance.costs.{}.", kStanceCostNames[i]);
        const auto& cost = r.stance_costs[i];
#define PAT_REL_CHECK(name, lo, hi) PAT_RULES_CHECK(in_range<E>(prefix + #name, cost.name, lo, hi));
        PAT_RELIGION_STANCE_COST_FIELDS(PAT_REL_CHECK)
#undef PAT_REL_CHECK
        if (cost.faith == 0 || static_cast<std::size_t>(cost.faith) > r.faiths.size())
            return fail<E>("unknown faith", prefix + "faith");
        const auto& faith = r.faiths[cost.faith - 1U];
        const bool schism = i == 0;
        if (!schism && faith.status != FaithStatus::Official)
            return fail<E>("support returns to the official faith", prefix + "faith");
        if (schism && (faith.status != FaithStatus::Persecuted || faith.family != official->family))
            return fail<E>("schism leads to a persecuted faith of the official family", prefix + "faith");
    }
    if (r.stance_costs[0].favor > r.favor_schism_cap)
        return fail<E>("schism favour exceeds the schism cap", "stance.costs.schism.favor");

    for (std::size_t i = 0; i < r.trait_hints.size(); ++i) {
        const auto& hint = r.trait_hints[i];
        PAT_RULES_CHECK(in_range<E>("ai.trait_hints." + hint.trait, hint.faith_schism, -100, 100));
    }
    return core::Result<void, E>::ok();
}

}  // namespace pat::sim::religion
