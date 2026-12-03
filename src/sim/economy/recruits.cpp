#include "pat/sim/economy/recruits.hpp"

#include "pat/core/assert.hpp"
#include "pat/sim/economy/administrator.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/policy.hpp"
#include "pat/sim/economy/production.hpp"
#include "pat/sim/economy/tables.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <cstddef>

namespace pat::sim::economy {

namespace {

/// Level index clamped into the table, like the taxes and the moods do.
std::int32_t level_permille(const RecruitRules& recruit, std::uint8_t level) noexcept {
    if (recruit.level_count <= 0) {
        return kPermilleOne;
    }
    const auto last = static_cast<std::size_t>(recruit.level_count - 1);
    return recruit.levels[std::min<std::size_t>(level, last)].recruit_permille;
}

/// sum of size x share / 1000 over the recruit groups, each truncated.
std::int64_t base_people(const RecruitRules& recruit,
                         const std::array<std::uint32_t, kGroupCount>& size) noexcept {
    std::int64_t base = 0;
    for (const Group group : kRecruitGroups) {
        const std::size_t g = index_of(group);
        base += mul_permille(static_cast<std::int64_t>(size[g]), recruit.share_permille[g]);
    }
    return base;
}

std::uint32_t to_people(std::int64_t value) noexcept {
    return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, kMaxProvincePersons));
}

}  // namespace

std::uint32_t
compute_recruit_cap(const EconomyRules& rules, const RecruitInput& input, Breakdown* breakdown) {
    const RecruitRules& recruit = rules.recruit;
    const std::int64_t base = base_people(recruit, input.size);
    const bool anarchy = control_state(rules.control, input.control) == ControlState::Anarchy;

    struct Step {
        std::uint16_t code;
        std::int32_t permille;
    };
    const std::array<Step, 3> steps{{
        {term::kRecruitPolicy, level_permille(recruit, input.level)},
        {term::kRecruitBuildings, input.buildings_permille},
        {term::kRecruitControl, control_permille(input.control)},
    }};

    if (breakdown != nullptr) {
        breakdown->begin(term::kRecruitCap, Unit::People, 0);
        (void)breakdown->add_term(kRootNode, term::kRecruitBase, base);
    }
    std::int64_t running = base;
    for (const Step& step : steps) {
        const std::int64_t next = mul_permille(running, step.permille);
        if (breakdown != nullptr && step.permille != kPermilleOne) {
            (void)breakdown->add_step(kRootNode, step.code, running, next, step.permille);
        }
        running = next;
    }
    if (anarchy) {
        if (breakdown != nullptr && running != 0) {
            (void)breakdown->add_step(kRootNode, term::kRecruitAnarchy, running, 0);
        }
        running = 0;
    }
    // The quota is deducted from the bounded potential, including under unusually generous rules.
    const std::int64_t capped = to_people(running);
    if (breakdown != nullptr && capped != running) {
        (void)breakdown->add_step(kRootNode, term::kRecruitCapLimit, running, capped);
    }
    running = capped;
    // The part of the recruit quota assigned to this province reduces its potential to no less than zero.
    const std::int64_t quota = std::min<std::int64_t>(running, input.quota_pending);
    if (breakdown != nullptr && quota != 0) {
        (void)breakdown->add_term(kRootNode, term::kRecruitQuota, -quota);
    }
    const std::uint32_t cap = to_people(running - quota);
    if (breakdown != nullptr) {
        breakdown->set_total(cap);
        PAT_ASSERT(breakdown->is_consistent(), "the recruit breakdown must add up to the potential");
    }
    return cap;
}

RecruitResult compute_recruit_pool(const EconomyRules& rules, const RecruitInput& input) {
    RecruitResult out;
    out.cap = compute_recruit_cap(rules, input);
    const auto pool = static_cast<std::int64_t>(input.pool);
    const auto cap = static_cast<std::int64_t>(out.cap);
    if (pool >= cap) {
        out.new_pool = out.cap;  // a cap that fell cuts the pool at once
    } else {
        const std::int32_t regen = std::clamp(rules.recruit.regen_permille, 0, kPermilleOne);
        std::int64_t step = mul_permille(cap - pool, regen);
        if (step == 0 && regen > 0) {
            step = 1;  // arrives exactly instead of crawling forever
        }
        out.new_pool = static_cast<std::uint32_t>(std::min(cap, pool + step));
    }
    PAT_ASSERT(out.new_pool <= out.cap, "the pool never exceeds the potential after a month");
    return out;
}

std::uint32_t recruit_ceiling(const EconomyRules& rules, const std::array<std::uint32_t, kGroupCount>& size) {
    std::int32_t best = 0;
    for (std::int32_t i = 0; i < rules.recruit.level_count; ++i) {
        best = std::max(best, rules.recruit.levels[static_cast<std::size_t>(i)].recruit_permille);
    }
    if (rules.recruit.level_count <= 0) {
        best = kPermilleOne;
    }
    // rounded UP, so that the bound stays above the chain of truncated multiplications of the formula
    best = static_cast<std::int32_t>(
        (static_cast<std::int64_t>(best) * max_building_recruit_permille(rules) + kPermilleOne - 1) /
        kPermilleOne);
    return to_people(mul_permille(base_people(rules.recruit, size), best));
}

std::uint64_t recruit_population(const std::array<std::uint32_t, kGroupCount>& size) noexcept {
    std::uint64_t total = 0;
    for (const Group group : kRecruitGroups) {
        total += size[index_of(group)];
    }
    return total;
}

std::array<std::uint32_t, kGroupCount> split_conscription(const std::array<std::uint32_t, kGroupCount>& size,
                                                          std::uint32_t count) noexcept {
    std::array<std::uint32_t, kGroupCount> take{};
    const std::uint64_t total = recruit_population(size);
    if (total == 0 || count == 0) {
        return take;
    }
    const std::uint64_t want = std::min<std::uint64_t>(count, total);
    std::uint64_t given = 0;
    for (const Group group : kRecruitGroups) {
        const std::size_t g = index_of(group);
        take[g] = static_cast<std::uint32_t>(want * size[g] / total);  // <= size[g] since want <= total
        given += take[g];
    }
    // the remainder (fewer than one person per group): one at a time, in the order of kRecruitGroups
    while (given < want) {
        for (const Group group : kRecruitGroups) {
            const std::size_t g = index_of(group);
            if (given < want && take[g] < size[g]) {
                ++take[g];
                ++given;
            }
        }
    }
    PAT_ASSERT(given == want, "a conscription takes exactly what it was asked for");
    return take;
}

namespace {

RecruitInput gross_recruit_input(const World& world, const EconomyRules& rules, ProvinceId province) {
    RecruitInput in;
    const EconomyState& e = world.economy();
    const std::size_t p = province.index();
    for (std::size_t g = 0; g < kGroupCount; ++g) {
        in.size[g] = e.groups.size[p * kGroupCount + g];
    }
    in.control = e.provinces.control[p];
    const ProvinceModifiers modifiers = province_modifiers(world, rules, nullptr, province);
    in.level = modifiers.recruit_level;
    in.buildings_permille = modifiers.recruit_permille;
    in.pool = e.provinces.recruit_pool[p];
    return in;
}

}  // namespace

ProvinceRecruitInputs::ProvinceRecruitInputs(const World& world, const EconomyRules& rules)
    : world_(world), rules_(rules) {
    const QuotaTable& quotas = world.economy().quotas;
    const Date today = world.today();
    for (std::size_t row = 0; row < quotas.size(); ++row) {
        if (quotas.kind[row] == static_cast<std::uint8_t>(QuotaKind::Recruits) &&
            quotas.period_start[row] <= today && today < quotas.deadline[row]) {
            auto& pending = allocations_[quotas.dynasty[row]].remaining;
            pending = saturating_add(pending, quotas.amount[row]);
        }
    }
}

RecruitInput ProvinceRecruitInputs::for_province(ProvinceId province) {
    if (!world_.economy_present() || !world_.exists(province)) {
        return {};
    }
    RecruitInput input = gross_recruit_input(world_, rules_, province);
    if (allocations_.empty()) {
        return input;
    }
    const auto found = allocations_.find(world_.provinces().owner[province.index()]);
    if (found == allocations_.end() || found->second.remaining == 0) {
        return input;
    }
    Allocation& allocation = found->second;
    if (allocation.provinces.empty()) {
        const auto provinces = world_.provinces_of(found->first);
        allocation.provinces.assign(provinces.begin(), provinces.end());
        std::sort(allocation.provinces.begin(), allocation.provinces.end());
    }
    while (allocation.remaining > 0 && allocation.next < allocation.provinces.size() &&
           allocation.provinces[allocation.next] < province) {
        const ProvinceId prior = allocation.provinces[allocation.next++];
        const auto gross = compute_recruit_cap(rules_, gross_recruit_input(world_, rules_, prior));
        allocation.remaining -= std::min<std::int64_t>(allocation.remaining, gross);
    }
    input.quota_pending = static_cast<std::uint32_t>(
        std::min<std::int64_t>(allocation.remaining, compute_recruit_cap(rules_, input)));
    return input;
}

RecruitInput recruit_input(const World& world, const EconomyRules& rules, ProvinceId province) {
    return ProvinceRecruitInputs(world, rules).for_province(province);
}

void apply_province_recruits(World& world, ProvinceId province, const RecruitResult& result) {
    if (!world.economy_present() || !world.exists(province)) {
        return;
    }
    world.economy_columns_mut().recruit_pool[province.index()] = result.new_pool;
}

RecruitResult step_province_recruits(World& world,
                                     const EconomyRules& rules,
                                     ProvinceId province,
                                     ProvinceRecruitInputs* inputs) {
    if (!world.economy_present() || !world.exists(province)) {
        return {};
    }
    const RecruitInput input =
        inputs != nullptr ? inputs->for_province(province) : recruit_input(world, rules, province);
    const RecruitResult result = compute_recruit_pool(rules, input);
    apply_province_recruits(world, province, result);
    return result;
}

Breakdown explain_recruit_cap(const World& world, const EconomyRules& rules, ProvinceId province) {
    Breakdown out;
    (void)compute_recruit_cap(rules, recruit_input(world, rules, province), &out);
    return out;
}

}  // namespace pat::sim::economy
