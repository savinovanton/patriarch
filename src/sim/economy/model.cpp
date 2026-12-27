#include "pat/core/assert.hpp"
#include "pat/sim/economy/modifiers.hpp"
#include "pat/sim/economy/recruits.hpp"
#include "pat/sim/economy/settlement.hpp"
#include "pat/sim/economy/taxes.hpp"
#include "pat/sim/world.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace pat::sim::economy {
void ModifierCache::mark(std::size_t province) noexcept {
    if (province < clean_.size() && clean_[province] != 0) {
        clean_[province] = 0;
        --clean_count_;
    }
}

void ModifierCache::mark_all() noexcept {
    std::fill(clean_.begin(), clean_.end(), std::uint8_t{0});
    clean_count_ = 0;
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

bool can_afford(const World& world, AccountRef account, Kopecks cost_kop) noexcept {
    const auto row = world.resolve_account(account);
    if (!row) {
        return false;
    }
    return cost_kop <= 0 || world.economy().accounts.treasury(*row) >= cost_kop;
}

std::optional<AccountRef> income_recipient(const World& world, ProvinceId province) {
    if (!world.economy_present() || !world.exists(province)) {
        return std::nullopt;
    }
    const std::size_t p = province.index();
    switch (static_cast<OwnerKind>(world.economy().provinces.owner_kind[p])) {
        case OwnerKind::Dynasty: {
            const DynastyId owner = world.provinces().owner[p];
            if (owner.valid() && world.resolve_account(AccountRef::of(owner))) {
                return AccountRef::of(owner);
            }
            return std::nullopt;
        }
        case OwnerKind::Crown:
            return AccountRef::crown();
        case OwnerKind::Unowned:
        case OwnerKind::Church:
        case OwnerKind::Free:
            return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace pat::sim::economy
