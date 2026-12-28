#include "pat/sim/influence_rules.hpp"

#include "pat/core/hash_stream.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/rules_check.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <format>
#include <numeric>

namespace pat::sim {

const InfluenceRules& influence_rules(const CommandContent& content) {
    static const auto defaults = InfluenceRules::defaults();
    return content.influence == nullptr ? defaults : *content.influence;
}

InfluenceRules InfluenceRules::defaults() noexcept {
    InfluenceRules rules;
    rules.rank_x100 = {0, 25, 50, 100, 150};
    rules.office_x100 = {0, 40, 20, 100, 80, 30, 80, 20, 60, 100, 120, 150, 120, 250};
    return rules;
}

std::uint64_t InfluenceRules::hash() const noexcept {
    core::HashStream hash;
#define PAT_INFLUENCE_HASH(group, key, name, type, def, lo, hi) hash.i32(name);
    PAT_INFLUENCE_SCALARS(PAT_INFLUENCE_HASH)
#undef PAT_INFLUENCE_HASH
    for (const auto value : rank_x100)
        hash.i32(value);
    for (const auto value : office_x100)
        hash.i32(value);
    return hash.value();
}

core::Result<void, InfluenceRulesError> validate(const InfluenceRules& rules) {
    using E = InfluenceRulesError;
    using namespace rules_check;
#define PAT_INFLUENCE_CHECK(group, key, name, type, def, lo, hi)                                             \
    PAT_RULES_CHECK(in_range<E>(#group "." #key, rules.name, lo, hi));
    PAT_INFLUENCE_SCALARS(PAT_INFLUENCE_CHECK)
#undef PAT_INFLUENCE_CHECK
    for (std::size_t i = 0; i < rules.rank_x100.size(); ++i) {
        PAT_RULES_CHECK(
            in_range<E>(std::format("income.rank[{}]", i), rules.rank_x100[i], 0, kMaxInfluenceX100));
    }
    PAT_RULES_CHECK(in_range<E>("income.office", rules.office_x100[0], 0, 0));
    for (std::size_t i = 1; i < rules.office_x100.size(); ++i) {
        PAT_RULES_CHECK(
            in_range<E>(std::format("income.office[{}]", i), rules.office_x100[i], 0, kMaxInfluenceX100));
    }
    return Check<E>::ok();
}

namespace {

using economy::Breakdown;
using economy::kRootNode;
using economy::Unit;
namespace term = influence_term;

constexpr std::size_t kBuiltInOfficeCount = term::kOtherOffices - term::kOfficeFirst;

struct OfficeIncome {
    std::int32_t holding_count = 0;
    std::array<std::int32_t, kBuiltInOfficeCount + 1> income_x100{};
};

bool in_disgrace(const World& world, CharacterId character) noexcept {
    const auto* disgrace = world.court_disgrace(character);
    return disgrace != nullptr && disgrace->until > world.today();
}

template <typename FindOfficeIncome>
void collect_offices(const World& world, const InfluenceRules& rules, FindOfficeIncome find) noexcept {
    for (const auto& office : world.court().offices) {
        if (!world.is_alive(office.holder))
            continue;
        auto* offices = find(world.characters().dynasty[office.holder.index()]);
        if (offices == nullptr)
            continue;
        ++offices->holding_count;
        if (!in_disgrace(world, office.holder)) {
            // Keep room in the breakdown for the other income terms even with modded office types.
            const auto bucket = std::min<std::size_t>(office.type, kBuiltInOfficeCount + 1) - 1;
            offices->income_x100[bucket] += rules.office_x100[office.type];
        }
    }
}

OfficeIncome offices_of(const World& world, const InfluenceRules& rules, DynastyId dynasty) noexcept {
    OfficeIncome offices;
    collect_offices(
        world, rules, [&](DynastyId holder_house) { return holder_house == dynasty ? &offices : nullptr; });
    return offices;
}

std::int32_t cap_from(const InfluenceRules& rules,
                      std::int32_t rank,
                      std::int32_t holding_count,
                      Breakdown* breakdown) noexcept {
    const auto base = std::min(rules.cap_base_x100, rules.cap_max_x100);
    const auto with_rank = std::min(rules.cap_max_x100, base + rules.cap_per_rank_x100 * rank);
    const auto cap = std::min(rules.cap_max_x100, with_rank + rules.cap_per_office_x100 * holding_count);
    if (breakdown != nullptr) {
        breakdown->begin(term::kCap, Unit::Hundredths, cap);
        breakdown->add_term(kRootNode, term::kCapBase, base);
        breakdown->add_term(kRootNode, term::kCapRank, with_rank - base);
        breakdown->add_term(kRootNode, term::kCapOffices, cap - with_rank);
    }
    return cap;
}

InfluenceIncome
apply_cap(const InfluenceRules& rules, std::int32_t income, std::int32_t balance, std::int32_t cap) noexcept {
    InfluenceIncome result;
    result.income_x100 = income;
    if (income < 0) {
        result.delta_x100 = std::max(income, -balance);
        return result;
    }
    result.gain_x100 = std::min(income, std::max(0, cap - balance));
    result.lost_x100 = income - result.gain_x100;
    if (balance > cap && rules.over_cap_decay_permille > 0) {
        result.decay_x100 = std::max(1, (balance - cap) * rules.over_cap_decay_permille / 1000);
    }
    result.delta_x100 = result.gain_x100 - result.decay_x100;
    return result;
}

InfluenceIncome income_with_offices(const World& world,
                                    const InfluenceRules& rules,
                                    const MarriageRules& marriage_rules,
                                    DynastyId dynasty,
                                    const OfficeIncome& offices,
                                    Breakdown* breakdown) noexcept {
    const auto& dynasties = world.dynasties();
    const auto rank = honor_rank(marriage_rules, dynasties.honor[dynasty.index()]);
    const auto members = world.members_of(dynasty);
    const auto office_sum = std::accumulate(offices.income_x100.begin(), offices.income_x100.end(), 0);
    const auto office_income = std::min(rules.office_cap_x100, office_sum);
    const bool crown = world.economy_present() && world.economy().meta.crown_dynasty == dynasty;
    const auto favor =
        crown ? 0
              : (world.court_favor_x100(dynasty) - court::kDefaultFavorX100) * rules.favor_permille / 1000;
    const auto unity_offset = dynasties.unity[dynasty.index()].raw() - 50 * core::Fixed32::one_raw;
    const auto unity = static_cast<std::int32_t>(std::int64_t{unity_offset} * rules.unity_x100_per_point /
                                                 core::Fixed32::one_raw);
    const auto disgraced =
        std::ranges::count_if(members, [&](CharacterId member) { return in_disgrace(world, member); });
    const auto disgrace = -static_cast<std::int32_t>(
        std::min<std::int64_t>(rules.disgrace_cap_x100, std::int64_t{disgraced} * rules.disgrace_x100));
    const auto arrears = world.treasury(economy::AccountRef::of(dynasty)) < 0 ? -rules.arrears_x100 : 0;
    const auto house = members.empty() ? 0 : rules.house_x100;
    const auto rank_income = rules.rank_x100[static_cast<std::size_t>(rank)];
    const auto raw = house + rank_income + office_income + favor + unity + disgrace + arrears;
    const auto income = std::clamp(raw, rules.monthly_min_x100, rules.monthly_max_x100);
    const auto cap = cap_from(rules, rank, offices.holding_count, nullptr);
    const auto result = apply_cap(rules, income, world.influence_x100(dynasty), cap);

    if (breakdown != nullptr) {
        breakdown->begin(term::kIncome, Unit::Hundredths, result.delta_x100);
        breakdown->add_term(kRootNode, term::kHouse, house);
        breakdown->add_term(kRootNode, term::kRank, rank_income);
        const auto office_node = breakdown->add_term(kRootNode, term::kOffices, office_income);
        for (std::size_t i = 0; i < offices.income_x100.size(); ++i) {
            if (offices.income_x100[i] != 0) {
                breakdown->add_term(
                    office_node, static_cast<std::uint16_t>(term::kOfficeFirst + i), offices.income_x100[i]);
            }
        }
        breakdown->add_remainder(office_node, term::kOfficeClamp);
        breakdown->add_term(kRootNode, term::kFavor, favor);
        breakdown->add_term(kRootNode, term::kUnity, unity);
        breakdown->add_term(kRootNode, term::kDisgrace, disgrace);
        breakdown->add_term(kRootNode, term::kArrears, arrears);
        if (income != raw)
            breakdown->add_step(kRootNode, term::kClamp, raw, income);
        if (result.lost_x100 != 0)
            breakdown->add_term(kRootNode, term::kLostOverCap, -result.lost_x100);
        if (result.decay_x100 != 0)
            breakdown->add_term(kRootNode, term::kOverCapDecay, -result.decay_x100);
        if (income < 0 && result.delta_x100 != income)
            breakdown->add_step(kRootNode, term::kBalanceFloor, income, result.delta_x100);
    }
    return result;
}

}  // namespace

InfluenceIncome influence_income(const World& world,
                                 const InfluenceRules& rules,
                                 const MarriageRules& marriage_rules,
                                 DynastyId dynasty,
                                 Breakdown* breakdown) noexcept {
    if (!world.exists(dynasty)) {
        if (breakdown != nullptr)
            breakdown->begin(term::kIncome, Unit::Hundredths, 0);
        return {};
    }
    return income_with_offices(
        world, rules, marriage_rules, dynasty, offices_of(world, rules, dynasty), breakdown);
}

std::vector<InfluenceIncome>
influence_income_all(const World& world, const InfluenceRules& rules, const MarriageRules& marriage_rules) {
    std::vector<OfficeIncome> offices(world.dynasties().size());
    collect_offices(world, rules, [&](DynastyId house) {
        return world.exists(house) ? &offices[house.index()] : nullptr;
    });
    std::vector<InfluenceIncome> incomes;
    incomes.reserve(offices.size());
    for (std::size_t i = 0; i < offices.size(); ++i) {
        const DynastyId dynasty(static_cast<std::uint32_t>(i));
        incomes.push_back(income_with_offices(world, rules, marriage_rules, dynasty, offices[i], nullptr));
    }
    return incomes;
}

std::int32_t influence_cap(const World& world,
                           const InfluenceRules& rules,
                           const MarriageRules& marriage_rules,
                           DynastyId dynasty,
                           Breakdown* breakdown) noexcept {
    if (!world.exists(dynasty)) {
        if (breakdown != nullptr)
            breakdown->begin(term::kCap, Unit::Hundredths, 0);
        return 0;
    }
    const auto rank = honor_rank(marriage_rules, world.dynasties().honor[dynasty.index()]);
    return cap_from(rules, rank, offices_of(world, rules, dynasty).holding_count, breakdown);
}

std::int32_t influence_shortfall(const World& world, DynastyId dynasty, std::int32_t price_x100) noexcept {
    return influence_shortfall(world.influence_x100(dynasty), price_x100);
}

}  // namespace pat::sim
