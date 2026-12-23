#include "pat/sim/relations_rules.hpp"

#include "pat/sim/dynasty_standing.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include "relations_trait_slots.hpp"

namespace pat::sim {

namespace {

using core::Fixed32;

using enum relations::TraitSlot;

constexpr auto kClashCap = Fixed32::from_int(20);
constexpr auto kKindredCap = Fixed32::from_int(15);
constexpr auto kKindredPressure = Fixed32::from_ratio(3, 2);
constexpr auto kClashStrong = Fixed32::from_int(-2);
constexpr auto kClashMedium = Fixed32::from_ratio(-3, 2);
constexpr auto kClashMild = Fixed32::from_int(-1);

constexpr auto kindred(relations::TraitSlot trait) noexcept {
    return RelationTraitPair{trait, trait, kKindredPressure, kKindredPressure, kKindredCap};
}

constexpr std::array kMediationCodes{
    relations_term::kMediationBase,
    relations_term::kMediationDiplomacy,
    relations_term::kMediationRespect,
    relations_term::kMediationTraits,
    relations_term::kMediationFreshness,
    relations_term::kMediationDepth,
};

}  // namespace

RelationsRules RelationsRules::defaults() {
    RelationsRules rules;
    rules.mediation.trait_bonuses = {{Cruel, -3}, {Merciful, 2}, {Proud, -2}, {Courtier, 2}, {Diplomat, 4}};
    rules.trait_pairs = {
        {Ambitious, Cautious, kClashStrong, kClashMedium, kClashCap},
        {Cruel, Merciful, kClashMedium, kClashStrong, kClashCap},
        kindred(Merciful),
        kindred(Generous),
        {Generous, Greedy, kClashMedium, kClashMedium, kClashCap},
        kindred(Devout),
        {Devout, Freethinker, kClashStrong, kClashStrong, kClashCap},
        kindred(Freethinker),
        {Proud, Proud, kClashStrong, kClashStrong, kClashCap},
        {Lazy, Steward, kClashMild, kClashMedium, kClashCap},
        kindred(Scholar),
        kindred(Warrior),
    };
    return rules;
}

namespace {
template <class Visit>
void for_each_house_conflict(const World& world, Visit visit) {
    // One row per unordered pair, even when both directions are hostile.
    for (const auto& pair : world.feud_rows()) {
        if (pair.effective_level() >= FeudLevel::Rivalry)
            visit(world.characters().dynasty[pair.lo.index()]);
    }
}
}  // namespace

std::int32_t house_conflict_count(const World& world, DynastyId house) {
    std::int32_t count = 0;
    for_each_house_conflict(world, [&](DynastyId owner) {
        if (owner == house)
            ++count;
    });
    return count;
}

void house_conflict_counts(const World& world, std::vector<std::int32_t>& counts) {
    counts.assign(world.dynasties().size(), 0);
    for_each_house_conflict(world, [&](DynastyId owner) { ++counts[owner.index()]; });
}

FeudLevel feud_level_for(Fixed32 opinion, FeudLevel current, const RelationsRules& rules) noexcept {
    for (std::size_t index = rules.enter.size(); index > 0; --index) {
        const auto level = static_cast<FeudLevel>(index);
        const auto enter = rules.enter[index - 1];
        const auto threshold = level <= current ? enter + rules.hysteresis : enter;
        if (opinion <= threshold)
            return level;
    }
    return FeudLevel::None;
}

bool has_heir_rivalry_trait(std::span<const std::uint16_t> traits) noexcept {
    return std::ranges::any_of(traits, [](std::uint16_t slot) { return slot == Ambitious || slot == Proud; });
}

Fixed32 mediation_power(const RelationsRules& rules,
                        const MediationInput& input,
                        economy::Breakdown* explain) noexcept {
    const auto& mediation = rules.mediation;
    std::int32_t traits = 0;
    for (const auto& bonus : mediation.trait_bonuses) {
        if (std::ranges::find(input.head_traits, bonus.slot) != input.head_traits.end())
            traits += bonus.points;
    }
    const auto age = static_cast<std::int64_t>(input.today.days()) - input.since.days();
    const bool fresh = input.level != FeudLevel::None && input.today != kNoDate && input.since != kNoDate &&
                       age >= 0 && age < mediation.fresh_days;
    const auto depth = std::max(0, static_cast<int>(input.level) - 1);
    const auto respect = (std::clamp(input.opinion_a_to_head, -kOpinionLimit, kOpinionLimit) +
                          std::clamp(input.opinion_b_to_head, -kOpinionLimit, kOpinionLimit)) /
                         20;
    const std::array terms{
        Fixed32::from_int(mediation.base),
        std::clamp(input.diplomacy, Fixed32{}, kSkillMax),
        respect,
        Fixed32::from_int(traits),
        Fixed32::from_int(fresh ? -mediation.fresh_penalty : 0),
        Fixed32::from_int(-mediation.depth_penalty * depth),
    };

    const auto factor = input.head_is_party ? mediation.head_party_power_permille : 1000;
    Fixed32 subtotal;
    if (explain != nullptr)
        explain->begin(relations_term::kMediationPower, economy::Unit::Points, 0);
    for (std::size_t i = 0; i < terms.size(); ++i) {
        if (explain != nullptr) {
            // Difference of scaled subtotals preserves additivity after fixed-point truncation.
            explain->add_step(economy::kRootNode,
                              kMediationCodes[i],
                              subtotal.mul_permille(factor).raw(),
                              (subtotal + terms[i]).mul_permille(factor).raw());
        }
        subtotal += terms[i];
    }
    const auto power = subtotal.mul_permille(factor);
    if (explain != nullptr)
        explain->set_total(power.raw());
    return power;
}

Fixed32 mediation_delta(const RelationsRules& rules, Fixed32 power) noexcept {
    return std::clamp(power / 2,
                      Fixed32::from_int(rules.mediation.mediate_min),
                      Fixed32::from_int(rules.mediation.mediate_max));
}

Cooperation cooperation(const CooperationRules& rules,
                        const FeudRow& row,
                        Date today,
                        CooperationKind kind,
                        economy::Breakdown* explain) noexcept {
    const auto factor = [&](FeudLevel level) {
        if (level == FeudLevel::Feud)
            return 0;
        return level == FeudLevel::Rivalry ? rules.rivalry_permille : 1000;
    };
    const auto level = row.consequence_level(today);
    const auto value = factor(level);
    if (explain != nullptr) {
        using namespace relations_term;
        explain->begin(kCooperation, economy::Unit::Permille, value);
        explain->add_term(economy::kRootNode, kCooperationBase, 1000);
        const auto stored = row.effective_level();
        if (stored >= FeudLevel::Rivalry) {
            const auto code = stored == FeudLevel::Feud ? kCooperationFeud : kCooperationRivalry;
            const auto before = factor(stored);
            explain->add_step(economy::kRootNode, code, 1000, before);
            if (level != stored)
                explain->add_step(economy::kRootNode, kCooperationTruce, before, value);
        }
    }
    const bool refused = level == FeudLevel::Feud && kind != CooperationKind::Council;
    return {value, refused ? FeudDenial::FeudRefusal : FeudDenial::None, level};
}

Cooperation cooperation(const World& world,
                        const CooperationRules& rules,
                        CharacterId a,
                        CharacterId b,
                        CooperationKind kind,
                        economy::Breakdown* explain) noexcept {
    const auto* pair = world.feud_rows().empty() ? nullptr : world.feud_pair(a, b);
    if (pair == nullptr && explain == nullptr)
        return {};
    const FeudRow empty{};
    return cooperation(rules, pair == nullptr ? empty : *pair, world.today(), kind, explain);
}

Cooperation cooperation(const World& world,
                        CharacterId a,
                        CharacterId b,
                        CooperationKind kind,
                        economy::Breakdown* explain) noexcept {
    return cooperation(world, world.cooperation_rules(), a, b, kind, explain);
}

Cooperation cooperation_with_head(const World& world, CharacterId member, CooperationKind kind) {
    if (world.feud_rows().empty() || !world.is_alive(member))
        return {};
    const auto head = family_acting_head(world, world.characters().dynasty[member.index()]);
    return cooperation(world, member, head, kind);
}

void count_relation_unity_pair(RelationUnityPairs& pairs, const FeudRow& row, Date today) noexcept {
    switch (row.consequence_level(today)) {
        case FeudLevel::Cooling:
            ++pairs.cooling;
            break;
        case FeudLevel::Rivalry:
            ++pairs.rivalry;
            break;
        case FeudLevel::Feud:
            if (row.level_lo_hi == row.level_hi_lo) {
                ++pairs.mutual_feud;
            } else {
                ++pairs.feud;
            }
            break;
        case FeudLevel::None:
            break;
    }
}

Fixed32 relation_unity_pressure(const RelationsRules& rules,
                                const RelationUnityPairs& pairs,
                                Fixed32 current_unity,
                                economy::Breakdown* explain) noexcept {
    const auto& unity = rules.unity_per_month;
    const auto tension = static_cast<std::int64_t>(pairs.cooling) * unity.cooling.raw() +
                         static_cast<std::int64_t>(pairs.rivalry) * unity.rivalry.raw();
    const auto feud = static_cast<std::int64_t>(pairs.feud) * unity.feud.raw() +
                      static_cast<std::int64_t>(pairs.mutual_feud) * unity.feud_mutual.raw();
    const auto pressure = std::min<std::int64_t>(tension + feud, unity.cap.raw());
    if (explain != nullptr) {
        const auto drift = monthly_unity_drift(current_unity).raw();
        explain->begin(relations_term::kUnity, economy::Unit::Points, drift - pressure);
        explain->add_term(economy::kRootNode, relations_term::kUnityDrift, drift);
        explain->add_term(economy::kRootNode, relations_term::kUnityTension, -tension);
        explain->add_term(economy::kRootNode, relations_term::kUnityFeud, -feud);
        explain->add_step(economy::kRootNode, relations_term::kUnityCap, -tension - feud, -pressure);
    }
    return Fixed32::from_raw(static_cast<std::int32_t>(-pressure));
}

}  // namespace pat::sim
