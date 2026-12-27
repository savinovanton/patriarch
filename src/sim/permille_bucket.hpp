#pragma once

#include <cstdint>

namespace pat::sim {

/// `roll` as a per-mille bucket 0...999 (multiply-high, no rejection).
[[nodiscard]] constexpr std::uint64_t permille_bucket(std::uint32_t roll) noexcept {
    return (static_cast<std::uint64_t>(roll) * 1000U) >> 32;
}

}  // namespace pat::sim
