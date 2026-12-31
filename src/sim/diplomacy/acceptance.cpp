#include "pat/sim/diplomacy/acceptance.hpp"

#include "pat/sim/ai/goal_affinity.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/diplomacy/opinion.hpp"
#include "pat/sim/diplomacy/rules.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/traits.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <numeric>

namespace pat::sim::diplomacy {
namespace {

constexpr std::int64_t kPoints = core::Fixed32::one_raw;

const TreatyRule* treaty_rule(const DiplomacyRules& rules, OfferKind kind) {
    const auto index = static_cast<std::uint8_t>(kind);
    return index >= 1 && index <= kLastTreatyKind ? &rules.treaties[index - 1] : nullptr;
}

bool active(const TreatyRow& row, Date today) {
    return row.start <= today && (row.end == kNoDate || today < row.end);
}

std::size_t treaty_count(const World& world, DynastyId house) {
    return static_cast<std::size_t>(std::ranges::count_if(world.diplomacy().treaties, [&](const auto& row) {
        return (row.a == house || row.b == house) && active(row, world.today());
    }));
}

TraitHintRule hints(const World& world,
                    const DiplomacyRules& rules,
                    DynastyId responder,
                    const TreatyQuery& query,
                    bool forecast) {
    TraitHintRule result;
    if (query.content == nullptr || query.content->traits == nullptr || !world.exists(responder))
        return result;
    const auto head = world.dynasties().head[responder.index()];
    if (!world.is_alive(head))
        return result;
    const std::span<const std::uint16_t> ids =
        forecast ? query.public_traits
                 : std::span<const std::uint16_t>(world.characters().traits[head.index()]);
    // Iterate the canonical hint list once: duplicate disclosure IDs cannot double-count a trait.
    for (std::size_t i = 0; i < kTraitHintNames.size(); ++i) {
        const bool present = std::ranges::any_of(ids, [&](std::uint16_t id) {
            const auto* definition = query.content->traits->find(id);
            return definition != nullptr && definition->key == kTraitHintNames[i];
        });
        if (present) {
            result.dipl_threshold += rules.trait_hints[i].dipl_threshold;
            result.dipl_greed += rules.trait_hints[i].dipl_greed;
            result.dipl_arrogance += rules.trait_hints[i].dipl_arrogance;
        }
    }
    return result;
}

std::int32_t money_value(std::int64_t amount_kop) {
    const auto amount = std::clamp(amount_kop, std::int64_t{0}, kMaxAmountKop);
    return static_cast<std::int32_t>(std::min<std::int64_t>(30, amount / 100 * 4 / 100));
}

bool supporter(const World& world, DynastyId responder, CharacterId claimant) {
    return world.is_alive(claimant) && world.characters().dynasty[claimant.index()] != responder;
}

struct Score {
    std::array<TreatyFactor, 7> factors{};
    // Children of value: base, duration, money, claim, debt, greed delta, clamp delta.
    std::array<std::int32_t, 7> value{};
    std::array<std::int32_t, 2> risk{};
    std::int32_t total = 0;
};

Score calculate(const World& world,
                const DiplomacyRules& rules,
                DynastyId responder,
                DynastyId proposer,
                OfferKind kind,
                const TreatyQuery& query,
                bool forecast) {
    Score result;
    const auto& terms = query.terms;
    const auto traits = hints(world, rules, responder, query, forecast);
    const auto* rule = treaty_rule(rules, kind);
    if (rule != nullptr)
        result.risk[0] = -rule->risk;
    auto& value = result.value;
    switch (kind) {
        case OfferKind::Alliance:
            value[0] = rule->base_value;
            value[1] = (rule->months - static_cast<std::int32_t>(terms.months)) / 12;
            break;
        case OfferKind::Pledge:
            value[0] = terms.depositor == 1 ? rule->base_value : 0;
            value[1] = (rule->months - static_cast<std::int32_t>(terms.months)) / 12;
            value[2] = money_value(terms.amount_kop) * (terms.depositor == 1 ? -1 : 1);
            break;
        case OfferKind::ClaimSupport:
            if (supporter(world, responder, terms.claimant)) {
                const CommandContent empty;
                const auto& content = query.content != nullptr ? *query.content : empty;
                const auto strength = crisis::claim_strength(world,
                                                             terms.claimant,
                                                             crisis::throne_predecessor(world),
                                                             content,
                                                             nullptr,
                                                             nullptr,
                                                             forecast ? proposer : DynastyId{});
                value[3] = strength.strength_x100 / 100 / 4 - 10;
                result.risk[0] = -rule->risk;
            } else {
                value[3] = 30;
                result.risk[0] = 0;
            }
            break;
        case OfferKind::Favor:
            value[0] = 5;  // Credit donor value, section 7.3.
            value[2] = -money_value(terms.amount_kop);
            break;
        case OfferKind::Dissolve:
            if (const auto* treaty = world.find_treaty(terms.treaty)) {
                const auto& original = rules.treaties[static_cast<std::uint8_t>(treaty->kind) - 1];
                value[0] = -original.base_value;
                if (treaty->kind == TreatyKind::Pledge && treaty->b == responder)
                    value[2] = -money_value(treaty->amount_kop);
            }
            break;
        default:
            break;
    }
    if (const auto* debt = world.find_favor(responder, proposer); debt != nullptr && debt->count > 0)
        value[4] = rules.accept_favor_call;
    const auto base = std::accumulate(value.begin(), value.end(), 0);
    if (base > 0)
        value[5] = base * traits.dipl_greed / 1000;
    const auto before_clamp = base + value[5];
    const auto benefit = std::clamp(before_clamp, -rules.accept_value_cap, rules.accept_value_cap);
    value[6] = benefit - before_clamp;

    std::int32_t grudges = 0;
    for (const auto& mod : world.relation_mods(responder, proposer))
        grudges += std::max(0, -mod_value(mod));
    result.risk[1] = -grudges * rules.accept_grudge_pm / 1000;

    std::int32_t goals = 0;
    if (!forecast) {
        if (world.find_ai_agent(responder) != nullptr) {
            if (query.content != nullptr && query.content->ai != nullptr) {
                const ai::AiView view(world, responder, *query.content->ai, nullptr, nullptr, query.content);
                goals = ai::goal_affinity(view, responder, kind).value_or(0);
            }
        } else if ((kind == OfferKind::Alliance || kind == OfferKind::Pledge) &&
                   (world.crisis_suspicion_x100(responder) >= 3000 || treaty_count(world, responder) == 0)) {
            goals = 5;
        } else if (kind == OfferKind::ClaimSupport && supporter(world, responder, terms.claimant)) {
            const auto* stance = world.find_crisis_stance(responder);
            if (stance != nullptr && stance->stance == crisis::Stance::Plotter)
                goals = 5;
        }
    }
    const auto* relation = world.find_relation(responder, proposer);
    const auto trust = relation != nullptr ? relation->trust : rules.trust_default;
    result.factors = {{{accept_term::kOpinion,
                        relation_opinion(world, rules, responder, proposer) * rules.accept_opinion_pm / 1000},
                       {accept_term::kTrust, (trust - 50) * rules.accept_trust_pm / 1000},
                       {accept_term::kValue, benefit},
                       {accept_term::kPower, fear(world, responder, proposer) - traits.dipl_arrogance},
                       {accept_term::kGoals, goals},
                       {accept_term::kEmperor,
                        -(world.crisis_suspicion_x100(proposer) / 100) * rules.accept_emperor_pm / 1000},
                       {accept_term::kRisk, result.risk[0] + result.risk[1]}}};
    for (const auto& factor : result.factors)
        result.total += factor.value;
    return result;
}

void explain(const Score& score, economy::Breakdown* out, bool forecast) {
    if (out == nullptr)
        return;
    out->begin(forecast ? accept_term::kForecast : accept_term::kScore,
               economy::Unit::Points,
               score.total * kPoints);
    for (const auto& factor : score.factors) {
        const auto parent = out->add_term(economy::kRootNode, factor.code, factor.value * kPoints);
        if (factor.code == accept_term::kValue) {
            for (std::size_t i = 0; i < score.value.size(); ++i)
                out->add_term(parent, static_cast<std::uint16_t>(20220 + i), score.value[i] * kPoints);
        } else if (factor.code == accept_term::kRisk) {
            out->add_term(parent, 20230, score.risk[0] * kPoints);
            out->add_term(parent, 20231, score.risk[1] * kPoints);
        }
    }
}

std::int32_t threshold(const World& world,
                       const DiplomacyRules& rules,
                       DynastyId responder,
                       DynastyId proposer,
                       OfferKind kind,
                       const TreatyQuery& query,
                       bool forecast,
                       economy::Breakdown* out) {
    const auto trait = hints(world, rules, responder, query, forecast).dipl_threshold;
    std::int32_t archetype = 0;
    if (!forecast) {
        if (const auto* agent = world.find_ai_agent(responder)) {
            if (agent->archetype == ai::Archetype::Schemer)
                archetype = rules.archetype_threshold_schemer;
            if (agent->archetype == ai::Archetype::Loyalist && kind == OfferKind::Alliance) {
                const auto* stance = world.find_crisis_stance(proposer);
                if (stance != nullptr && stance->stance == crisis::Stance::Loyalist)
                    archetype = rules.archetype_threshold_loyalist_with_loyalist;
            }
        }
    }
    const auto total = rules.accept_threshold + trait + archetype;
    if (out != nullptr) {
        out->begin(accept_term::kThreshold, economy::Unit::Points, total * kPoints);
        out->add_term(economy::kRootNode, 20251, rules.accept_threshold * kPoints);
        out->add_term(economy::kRootNode, 20252, trait * kPoints);
        out->add_term(economy::kRootNode, 20253, archetype * kPoints);
    }
    return total;
}

}  // namespace

TreatyDenial validate_treaty_terms(const World& world,
                                   const DiplomacyRules& rules,
                                   DynastyId responder,
                                   DynastyId proposer,
                                   OfferKind kind,
                                   const TreatyTerms& terms) {
    if (!world.diplomacy_enabled())
        return TreatyDenial::Disabled;
    if (proposer == responder || !world.exists(proposer) || !world.exists(responder) ||
        world.dynasty_extinct(proposer) || world.dynasty_extinct(responder))
        return TreatyDenial::NoHouse;
    const auto* rule = treaty_rule(rules, kind);
    if (rule == nullptr && kind != OfferKind::Favor && kind != OfferKind::Dissolve)
        return TreatyDenial::BadTerms;
    if (rule != nullptr && !rule->enabled)
        return TreatyDenial::KindDisabled;
    if (rule != nullptr && rule->system_only)
        return TreatyDenial::SystemOnly;
    if (rule != nullptr ? terms.months < rule->min_months || terms.months > rule->max_months
                        : terms.months != 0)
        return TreatyDenial::BadTerms;
    const bool paid = kind == OfferKind::Pledge || kind == OfferKind::Favor;
    if (terms.amount_kop < 0 || terms.amount_kop > kMaxAmountKop || paid != (terms.amount_kop > 0) ||
        terms.depositor > (kind == OfferKind::Pledge ? 1 : 0) ||
        (kind == OfferKind::Favor ? terms.favor_kind != FavorKind::Credit
                                  : terms.favor_kind != FavorKind::None))
        return TreatyDenial::BadTerms;
    if (kind == OfferKind::ClaimSupport) {
        if (!world.is_alive(terms.claimant) || world.find_crisis_claim(terms.claimant) == nullptr)
            return TreatyDenial::NoClaim;
        const auto claimant_house = world.characters().dynasty[terms.claimant.index()];
        if (claimant_house != proposer && claimant_house != responder)
            return TreatyDenial::NoClaim;
    } else if (terms.claimant.valid()) {
        return TreatyDenial::BadTerms;
    }
    if (kind == OfferKind::Dissolve) {
        const auto* treaty = world.find_treaty(terms.treaty);
        if (treaty == nullptr || !active(*treaty, world.today()) ||
            !((treaty->a == proposer && treaty->b == responder) ||
              (treaty->a == responder && treaty->b == proposer)))
            return TreatyDenial::TreatyGone;
        if (!rules.treaties[static_cast<std::uint8_t>(treaty->kind) - 1].breakable)
            return TreatyDenial::NotBreakable;
    } else if (terms.treaty != 0) {
        return TreatyDenial::BadTerms;
    }
    if (paid) {
        const auto minimum = kind == OfferKind::Pledge ? rules.pledge_min_rub : rules.favor_min_rub;
        const auto maximum = kind == OfferKind::Pledge ? rules.pledge_max_rub : rules.favor_max_rub;
        if (terms.amount_kop < static_cast<std::int64_t>(minimum) * 100 ||
            terms.amount_kop > static_cast<std::int64_t>(maximum) * 100)
            return TreatyDenial::BadTerms;
        if (!world.economy_present())
            return TreatyDenial::NoEconomy;
        const auto payer = kind == OfferKind::Favor || terms.depositor == 1 ? responder : proposer;
        if (!economy::can_afford(world, economy::AccountRef::of(payer), terms.amount_kop))
            return TreatyDenial::NoMoney;
    }
    return TreatyDenial::None;
}

std::int32_t treaty_accept_score(const World& world,
                                 const DiplomacyRules& rules,
                                 DynastyId responder,
                                 DynastyId proposer,
                                 OfferKind kind,
                                 const TreatyQuery& query,
                                 economy::Breakdown* out) {
    const auto score = calculate(world, rules, responder, proposer, kind, query, false);
    explain(score, out, false);
    return score.total;
}

std::int32_t treaty_accept_threshold(const World& world,
                                     const DiplomacyRules& rules,
                                     DynastyId responder,
                                     DynastyId proposer,
                                     OfferKind kind,
                                     const TreatyQuery& query,
                                     economy::Breakdown* out) {
    return threshold(world, rules, responder, proposer, kind, query, false, out);
}

TreatyDecision evaluate_treaty(const World& world,
                               const DiplomacyRules& rules,
                               DynastyId responder,
                               DynastyId proposer,
                               OfferKind kind,
                               const TreatyQuery& query,
                               std::uint8_t round,
                               economy::Breakdown* out) {
    if (out != nullptr)
        *out = {};
    TreatyDecision result;
    result.denial = validate_treaty_terms(world, rules, responder, proposer, kind, query.terms);
    if (result.denial == TreatyDenial::None && round > 1)
        result.denial = TreatyDenial::BadTerms;
    if (result.denial == TreatyDenial::None && in_feud(world, rules, responder, proposer))
        result.denial = TreatyDenial::Feud;
    if (result.denial == TreatyDenial::None &&
        treaty_count(world, responder) >= static_cast<std::size_t>(rules.limits_treaties_per_house))
        result.denial = TreatyDenial::Limit;
    if (result.denial != TreatyDenial::None)
        return result;

    auto score = calculate(world, rules, responder, proposer, kind, query, false);
    explain(score, out, false);
    result.scored = true;
    result.score = score.total;
    result.threshold = threshold(world, rules, responder, proposer, kind, query, false, nullptr);
    std::ranges::sort(score.factors, [](const TreatyFactor& a, const TreatyFactor& b) {
        const auto abs_a = std::abs(a.value);
        const auto abs_b = std::abs(b.value);
        return abs_a != abs_b ? abs_a > abs_b : a.code < b.code;
    });
    std::copy_n(score.factors.begin(), result.top.size(), result.top.begin());
    if (result.score >= result.threshold) {
        result.answer = Answer::Accept;
        return result;
    }
    if (round != 0 || result.score < result.threshold - rules.offers_counter_margin)
        return result;

    std::array<TreatyTerms, 2> candidates{query.terms, query.terms};
    std::size_t count = 0;
    // The documented section 7.4 order; no extra negotiation rounds or search.
    if (kind == OfferKind::Alliance) {
        candidates[0].months = 36;
        candidates[1].months = 24;
        count = 2;
    } else if (kind == OfferKind::Pledge) {
        if (query.terms.depositor == 0) {
            candidates[count++].amount_kop = query.terms.amount_kop * 3 / 2;
        }
        if (query.terms.months >= 12) {
            candidates[count].months = static_cast<std::uint16_t>(query.terms.months - 12);
            ++count;
        }
    } else if (kind == OfferKind::Favor) {
        candidates[0].amount_kop /= 2;
        count = 1;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& terms = candidates[i];
        if ((terms.months > query.terms.months) || terms == query.terms ||
            validate_treaty_terms(world, rules, responder, proposer, kind, terms) != TreatyDenial::None)
            continue;
        auto candidate = query;
        candidate.terms = terms;
        if (treaty_accept_score(world, rules, responder, proposer, kind, candidate) >= result.threshold) {
            result.answer = Answer::Counter;
            result.counter = terms;
            break;
        }
    }
    return result;
}

TreatyForecast treaty_forecast(const World& world,
                               const DiplomacyRules& rules,
                               DynastyId proposer,
                               DynastyId responder,
                               OfferKind kind,
                               const TreatyQuery& query,
                               economy::Breakdown* out) {
    const auto score = calculate(world, rules, responder, proposer, kind, query, true);
    explain(score, out, true);
    TreatyForecast result;
    result.score = score.total;
    result.threshold = threshold(world, rules, responder, proposer, kind, query, true, nullptr);
    if (result.score >= result.threshold + rules.accept_forecast_margin)
        result.likelihood = TreatyLikelihood::Likely;
    else if (result.score < result.threshold - rules.accept_forecast_margin)
        result.likelihood = TreatyLikelihood::Unlikely;
    return result;
}

}  // namespace pat::sim::diplomacy
