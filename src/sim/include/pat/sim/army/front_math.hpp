#pragma once

#include "pat/sim/army/front_terms.hpp"
#include "pat/sim/army/rules.hpp"
#include "pat/sim/army/tables.hpp"
#include "pat/sim/economy/breakdown.hpp"

#include <span>

namespace pat::sim::army {

struct FrontForce {
    const Army* unit = nullptr;
    int martial = 0;
};

struct FrontMonth {
    Front next;
    /// Newly entered success (-1) or defeat (+1) band; zero for exits and inactive states.
    std::int8_t crossed = 0;
    std::int64_t defence = 0;
};

[[nodiscard]] constexpr bool active_front(const Front& front) noexcept {
    return front.state == FrontState::War || front.state == FrontState::Tension;
}
[[nodiscard]] std::int8_t front_band(const ArmyRules&, const Front&, std::int32_t pressure) noexcept;
[[nodiscard]] bool
possible_front_pressure(const ArmyRules&, const Front&, const FrontMonth&, std::int32_t pressure) noexcept;

[[nodiscard]] std::int64_t front_power(const ArmyRules&, const Army&, int martial);

/// Monthly casualties use beginning-of-month pressure and the shared branch allocation.
[[nodiscard]] Composition front_loss(const ArmyRules&, const Front&, const Army&);

/// Pure monthly step, given only participating armies and the single army.front draw.
/// State, dates, and army rows remain unchanged. Peace/truce ignore the draw and only
/// decay pressure, clear its band, and reset the month's losses. Optional trees explain
/// the pressure and fatigue deltas (hundredths), including rounding and caps.
[[nodiscard]] FrontMonth front_month(const ArmyRules&,
                                     const Front&,
                                     std::span<const FrontForce>,
                                     std::uint64_t roll,
                                     economy::Breakdown* pressure = nullptr,
                                     economy::Breakdown* fatigue = nullptr);

}  // namespace pat::sim::army
