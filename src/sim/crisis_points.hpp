#pragma once

#include "pat/core/fixed.hpp"

#include <cstdint>

namespace pat::sim::crisis {

/// Breakdown uses the Fixed32 scale but can sum many individual terms before the final clamp.
[[nodiscard]] constexpr std::int64_t points_raw(std::int32_t hundredths) {
    return static_cast<std::int64_t>(hundredths) * core::Fixed32::one_raw / 100;
}

}  // namespace pat::sim::crisis
