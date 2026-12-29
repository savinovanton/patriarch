#pragma once

#include <cstdint>

namespace pat::sim::army::front_term {

inline constexpr std::uint16_t kPressure = 18450;
inline constexpr std::uint16_t kAggression = 18451;
inline constexpr std::uint16_t kNoise = 18452;
inline constexpr std::uint16_t kDefence = 18453;
inline constexpr std::uint16_t kDecay = 18454;
inline constexpr std::uint16_t kClamp = 18455;
inline constexpr std::uint16_t kFatigue = 18460;
inline constexpr std::uint16_t kTarget = 18461;
inline constexpr std::uint16_t kFatiguePressure = 18462;
inline constexpr std::uint16_t kFatigueLosses = 18463;

}  // namespace pat::sim::army::front_term
