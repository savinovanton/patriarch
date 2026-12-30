#include "pat/sim/army/rebel_math.hpp"

#include "pat/sim/army/rebel_terms.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>

namespace pat::sim::army {

RevoltPopulation revolt_population(const World& world, ProvinceId province) {
    if (!world.economy_present() || !world.exists(province))
        return {};
    const auto population = [&](economy::Group group) {
        return world.economy().groups.size[economy::group_row(province.index(), group)];
    };
    return {population(economy::Group::Peasants),
            population(economy::Group::Townsfolk),
            population(economy::Group::Cossacks)};
}

namespace {
std::int64_t eligible_people(RevoltPopulation population) noexcept {
    return static_cast<std::int64_t>(population.peasants) + population.townsfolk + population.cossacks;
}
}  // namespace

std::uint32_t revolt_size(const ArmyRules& rules,
                          RevoltPopulation population,
                          std::int32_t unrest,
                          economy::Breakdown* explanation) noexcept {
    const auto people = eligible_people(population);
    const auto share =
        unrest < rules.rebels_unrest_start
            ? 0
            : rules.rebels_share_min + (rules.rebels_share_max - rules.rebels_share_min) *
                                           (std::min(unrest, 100) - rules.rebels_unrest_start) /
                                           (100 - rules.rebels_unrest_start);
    const auto size = std::min<std::int64_t>(economy::mul_permille(people, share), rules.limits_max_size);
    if (explanation) {
        explanation->begin(rebel_term::kSize, economy::Unit::People, size);
        explanation->add_term(economy::kRootNode, rebel_term::kPopulation, people);
        explanation->add_step(economy::kRootNode, rebel_term::kShare, people, size, share);
    }
    return static_cast<std::uint32_t>(size);
}

RevoltForces revolt_forces(const ArmyRules& rules,
                           RevoltPopulation population,
                           std::int32_t unrest,
                           std::uint64_t roll) noexcept {
    return revolt_forces_at_size(rules, population, revolt_size(rules, population, unrest), roll);
}

RevoltForces revolt_forces_at_size(const ArmyRules& rules,
                                   RevoltPopulation population,
                                   std::uint32_t count,
                                   std::uint64_t roll) noexcept {
    const auto size = static_cast<std::int64_t>(count);
    const auto people = eligible_people(population);
    if (!size || size > people || size > rules.limits_max_size)
        return {};
    const auto d0 = roll % 1000;
    const auto d1 = (roll / 1000) % 1000;
    const auto cavalry_pm =
        std::min<std::int64_t>(rules.rebels_cavalry_max_pm,
                               static_cast<std::int64_t>(population.cossacks) * 1000 / people) +
        static_cast<std::int64_t>(d1) / rules.rebels_cavalry_noise_divisor;
    RevoltForces result;
    result.comp[0] = static_cast<std::uint32_t>(economy::mul_permille(size, rules.rebels_infantry_pm));
    // ArmyRules validates the cavalry share, including noise, against the 1000 permille budget.
    result.comp[1] =
        static_cast<std::uint32_t>(economy::mul_permille(size, static_cast<std::int32_t>(cavalry_pm)));
    result.comp[3] = static_cast<std::uint32_t>(size - static_cast<std::int64_t>(army_size(result.comp)));
    result.quality = static_cast<std::uint8_t>(rules.rebels_quality_base + d0 % rules.rebels_quality_range);
    return result;
}

}  // namespace pat::sim::army
