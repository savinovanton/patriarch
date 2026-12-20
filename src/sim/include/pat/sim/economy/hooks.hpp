#pragma once

#include "pat/core/fixed.hpp"
#include "pat/sim/economy/breakdown.hpp"
#include "pat/sim/economy/money.hpp"
#include "pat/sim/economy/types.hpp"
#include "pat/sim/entity_ids.hpp"

#include <array>
#include <cstdint>
#include <memory>

namespace pat::sim {
class World;

namespace economy {

inline constexpr auto kNeutralTaxFactors = [] {
    std::array<std::int32_t, kGroupCount> factors{};
    factors.fill(kPermilleOne);
    return factors;
}();

struct GroupReligionEffects {
    core::Fixed32 conflict{};
    std::int32_t tax_pm = kPermilleOne;
    [[nodiscard]] bool operator==(const GroupReligionEffects&) const = default;
};

/// One province read serves both F6 and F8. An absent source leaves both formulas unchanged.
struct ProvinceReligionEffects {
    std::array<core::Fixed32, kGroupCount> conflict{};
    std::array<std::int32_t, kGroupCount> tax_pm = kNeutralTaxFactors;
};

/// Large proof trees are built only for a requested explanation.
struct ReligionBreakdowns {
    std::array<Breakdown, kGroupCount> conflict{};
    std::array<Breakdown, kGroupCount> tax{};
};

class ReligionEffectSource {
public:
    virtual ~ReligionEffectSource() = default;
    virtual void province_effects(const World& world,
                                  ProvinceId province,
                                  ProvinceReligionEffects& out,
                                  ReligionBreakdowns* explain = nullptr) const = 0;
};

/// Session rules shared by immutable snapshots. Sources read the supplied world on each call.
struct EconomyHooks {
    std::shared_ptr<const ReligionEffectSource> religion = {};
};

[[nodiscard]] ProvinceReligionEffects
province_religion_effects(const World& world, ProvinceId province, ReligionBreakdowns* explain = nullptr);

}  // namespace economy
}  // namespace pat::sim
