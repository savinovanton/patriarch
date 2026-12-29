#pragma once

#include <cstdint>

namespace pat::sim::army::battle_term {

inline constexpr std::uint16_t kPower = 18000;
inline constexpr std::uint16_t kInfantry = 18001;
inline constexpr std::uint16_t kCavalry = 18002;
inline constexpr std::uint16_t kArtillery = 18003;
inline constexpr std::uint16_t kIrregular = 18004;
inline constexpr std::uint16_t kBase = 18005;
inline constexpr std::uint16_t kQuality = 18006;
inline constexpr std::uint16_t kExperience = 18007;
inline constexpr std::uint16_t kMorale = 18008;
inline constexpr std::uint16_t kSupply = 18009;
inline constexpr std::uint16_t kTerrain = 18010;
inline constexpr std::uint16_t kFortification = 18011;
inline constexpr std::uint16_t kCommander = 18012;
inline constexpr std::uint16_t kSally = 18013;
inline constexpr std::uint16_t kProbability = 18020;
inline constexpr std::uint16_t kAdvantage = 18021;
inline constexpr std::uint16_t kSigmoid = 18022;
inline constexpr std::uint16_t kProbabilityClamp = 18023;
inline constexpr std::uint16_t kLosses = 18030;
inline constexpr std::uint16_t kBaseLoss = 18031;
inline constexpr std::uint16_t kAssaultLoss = 18032;
inline constexpr std::uint16_t kInfantryLoss = 18033;
inline constexpr std::uint16_t kCavalryLoss = 18034;
inline constexpr std::uint16_t kArtilleryLoss = 18035;
inline constexpr std::uint16_t kIrregularLoss = 18036;

}  // namespace pat::sim::army::battle_term
