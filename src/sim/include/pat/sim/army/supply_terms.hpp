#pragma once

#include <cstdint>

namespace pat::sim::army::supply_term {

inline constexpr std::uint16_t kLimit = 18100;
inline constexpr std::uint16_t kPeasants = 18101;
inline constexpr std::uint16_t kTownsfolk = 18102;
inline constexpr std::uint16_t kCossacks = 18103;
inline constexpr std::uint16_t kTerrain = 18106;
inline constexpr std::uint16_t kSeason = 18107;
inline constexpr std::uint16_t kRelation = 18108;
inline constexpr std::uint16_t kBuildings = 18109;
inline constexpr std::uint16_t kNeed = 18110;
inline constexpr std::uint16_t kCover = 18111;
inline constexpr std::uint16_t kShortage = 18112;
inline constexpr std::uint16_t kAttrition = 18120;
inline constexpr std::uint16_t kDeficit = 18121;
inline constexpr std::uint16_t kWinter = 18122;
inline constexpr std::uint16_t kDays = 18123;

}  // namespace pat::sim::army::supply_term
