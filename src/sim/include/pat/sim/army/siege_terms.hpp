#pragma once

#include <cstdint>

namespace pat::sim::army::siege_term {

inline constexpr std::uint16_t kProgress = 18300;
inline constexpr std::uint16_t kInfantry = 18301;
inline constexpr std::uint16_t kCavalry = 18302;
inline constexpr std::uint16_t kArtillery = 18303;
inline constexpr std::uint16_t kIrregular = 18304;
inline constexpr std::uint16_t kDefence = 18305;
inline constexpr std::uint16_t kWalls = 18306;
inline constexpr std::uint16_t kGarrison = 18307;
inline constexpr std::uint16_t kProgressLimit = 18308;

// Assault success chance, casualty multiplier and eligibility, all in permille.
inline constexpr std::uint16_t kAssault = 18320;
inline constexpr std::uint16_t kAssaultMultiplier = 18321;
inline constexpr std::uint16_t kAssaultReady = 18322;

}  // namespace pat::sim::army::siege_term
