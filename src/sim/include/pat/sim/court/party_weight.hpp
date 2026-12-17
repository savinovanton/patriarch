#pragma once

#include "pat/sim/court_rules.hpp"

#include <algorithm>
#include <cstdint>

namespace pat::sim::court {

/// E10 party standings (court-model section 8.10). The caller selects which houses count.
[[nodiscard]] inline constexpr std::int32_t party_weight(std::int32_t honor,
                                                         const CourtBalance& balance) noexcept {
    return balance.party_base_weight +
           std::clamp(honor, 0, balance.party_honor_cap) / balance.party_honor_div;
}

}  // namespace pat::sim::court
