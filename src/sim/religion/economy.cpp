#include "pat/sim/religion/economy.hpp"

#include "pat/core/fixed.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/religion/rules.hpp"
#include "pat/sim/religion/shares.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <utility>

namespace pat::sim::religion {
namespace {

using core::Fixed32;
using economy::kPermilleOne;

struct FaithShares {
    std::int32_t owner_share_pm = 0;
    std::int32_t mismatch_share_pm = 0;
    std::int32_t owner_cohesion = 0;
    std::int32_t persecuted_share_pm = 0;
    std::int32_t tax_excess_weighted = 0;
    ChurchPolicy policy = ChurchPolicy::Tolerance;
};

const FaithDef* faith_by_id(const ReligionRules& rules, std::uint8_t id) {
    // The validated registry has dense stable IDs starting at 1.
    return id != 0 && id <= rules.faiths.size() ? &rules.faiths[id - 1] : nullptr;
}

std::optional<FaithShares>
province_shares(const World& world, const ReligionRules& rules, ProvinceId province) {
    if (!world.religion_enabled() || !world.exists(province)) {
        return std::nullopt;
    }

    FaithShares result;
    result.policy = world.religion().church.policy;
    const auto policy = static_cast<std::size_t>(result.policy);
    const auto owner = province_owner_faith(world, province);
    const auto row = world.province_faith(province);
    for (std::size_t i = 0; i < row.faith.size() && row.faith[i] != kEmptyFaith; ++i) {
        const auto share = row.share_pm[i];
        if (row.faith[i] == owner)
            result.owner_share_pm = share;
        const auto* faith = faith_by_id(rules, row.faith[i]);
        if (faith != nullptr && faith->status == FaithStatus::Persecuted) {
            result.persecuted_share_pm += share;
            if (result.policy != ChurchPolicy::Tolerance)
                result.tax_excess_weighted += share * (faith->tax_factor_pm[policy] - kPermilleOne);
        }
    }
    if (const auto* faith = faith_by_id(rules, owner)) {
        result.owner_cohesion = faith->cohesion;
        result.mismatch_share_pm = kPermilleOne - result.owner_share_pm;
    }
    return result;
}

economy::GroupReligionEffects group_effects(const std::optional<FaithShares>& shares,
                                            const ReligionRules& rules,
                                            const GroupEffect& group,
                                            economy::Breakdown* conflict,
                                            economy::Breakdown* tax) {
    std::array<Fixed32, 3> terms{};
    economy::GroupReligionEffects result;
    std::int32_t persecuted = 0;
    std::int32_t tax_factor = kPermilleOne;
    Fixed32 sum;
    if (shares) {
        const auto policy = static_cast<std::size_t>(shares->policy);
        persecuted = shares->persecuted_share_pm;
        terms[0] = Fixed32::from_ratio(group.mismatch * shares->mismatch_share_pm, kPermilleOne);
        terms[1] = Fixed32::from_ratio(-shares->owner_cohesion * shares->owner_share_pm, kPermilleOne);
        if (shares->policy != ChurchPolicy::Tolerance)
            terms[2] = Fixed32::from_ratio(group.persecution[policy] * persecuted, kPermilleOne);
        sum = std::accumulate(terms.begin(), terms.end(), Fixed32{});
        result.conflict = std::clamp(sum,
                                     Fixed32::from_int(rules.effects_conflict_min),
                                     Fixed32::from_int(rules.effects_conflict_max));
        if (group.taxed && persecuted > 0) {
            result.tax_pm += shares->tax_excess_weighted / kPermilleOne;
            tax_factor += shares->tax_excess_weighted / persecuted;
        }
    }
    if (conflict != nullptr) {
        conflict->begin(21200, economy::Unit::Points, result.conflict.raw());
        for (std::size_t i = 0; i < terms.size(); ++i)
            conflict->add_term(economy::kRootNode, static_cast<std::uint16_t>(21201 + i), terms[i].raw());
        if (sum != result.conflict)
            conflict->add_step(economy::kRootNode, 21204, sum.raw(), result.conflict.raw());
    }
    if (tax != nullptr) {
        tax->begin(21300, economy::Unit::Permille, result.tax_pm);
        tax->add_term(economy::kRootNode, 21303, kPermilleOne - persecuted);
        tax->add_term(economy::kRootNode, 21301, persecuted);
        tax->add_term(economy::kRootNode, 21302, result.tax_pm - kPermilleOne, tax_factor);
    }
    return result;
}

class ChurchEconomy final : public economy::ReligionEffectSource {
public:
    explicit ChurchEconomy(std::shared_ptr<const ReligionRules> rules) : rules_(std::move(rules)) {}

    void province_effects(const World& world,
                          ProvinceId province,
                          economy::ProvinceReligionEffects& out,
                          economy::ReligionBreakdowns* explain) const override {
        const auto shares = province_shares(world, *rules_, province);
        for (std::size_t g = 0; g < rules_->groups.size(); ++g) {
            const auto group = group_effects(shares,
                                             *rules_,
                                             rules_->groups[g],
                                             explain ? &explain->conflict[g] : nullptr,
                                             explain ? &explain->tax[g] : nullptr);
            out.conflict[g] = group.conflict;
            out.tax_pm[g] = group.tax_pm;
        }
    }

private:
    std::shared_ptr<const ReligionRules> rules_;
};

}  // namespace

economy::GroupReligionEffects religion_effects(const World& world,
                                               const ReligionRules& rules,
                                               ProvinceId province,
                                               economy::Group group,
                                               economy::Breakdown* conflict,
                                               economy::Breakdown* tax) {
    const auto index = economy::index_of(group);
    if (index >= rules.groups.size())
        return group_effects(std::nullopt, rules, {}, conflict, tax);
    return group_effects(province_shares(world, rules, province), rules, rules.groups[index], conflict, tax);
}

std::shared_ptr<const economy::ReligionEffectSource>
make_religion_effect_source(std::shared_ptr<const ReligionRules> rules) {
    return rules ? std::make_shared<const ChurchEconomy>(std::move(rules)) : nullptr;
}

}  // namespace pat::sim::religion