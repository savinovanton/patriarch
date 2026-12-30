#pragma once

#include "pat/sim/events/character_triggers.hpp"

namespace pat::sim::events {

inline constexpr std::uint16_t kValArmiesInProvince = 1320;
inline constexpr std::uint16_t kValTroopsInProvince = 1321;
inline constexpr std::uint16_t kTrigHasRebels = 1322;
inline constexpr std::uint16_t kValRebelStrength = 1323;
inline constexpr std::uint16_t kValFortressLevel = 1324;
inline constexpr std::uint16_t kTrigFortressHeldByRebels = 1325;
inline constexpr std::uint16_t kTrigUnderSiege = 1326;
inline constexpr std::uint16_t kValTerrain = 1327;
inline constexpr std::uint16_t kValDaysSinceBattle = 1328;
inline constexpr std::uint16_t kValDynastyTroops = 1329;
inline constexpr std::uint16_t kValDynastyArmies = 1330;
inline constexpr std::uint16_t kValArmyMoraleMin = 1331;
inline constexpr std::uint16_t kValArmyArrears = 1332;
inline constexpr std::uint16_t kValFrontContingent = 1333;
inline constexpr std::uint16_t kValManpowerReserve = 1334;
inline constexpr std::uint16_t kTrigCommandsArmy = 1335;
inline constexpr std::uint16_t kValCommanderArmySize = 1336;
inline constexpr std::uint16_t kValCommanderVictories = 1337;
inline constexpr std::uint16_t kValFrontState = 1338;
inline constexpr std::uint16_t kValFrontPressure = 1339;
inline constexpr std::uint16_t kValFrontFatigue = 1340;
inline constexpr std::uint16_t kValFrontEnemy = 1341;
inline constexpr std::uint16_t kValGuardSize = 1342;
inline constexpr std::uint16_t kValGuardMorale = 1343;
inline constexpr std::uint16_t kValCrownManpower = 1344;

/// Shared filter for troop counts and removals. The fourth enum value denotes any side.
[[nodiscard]] ArgSpec army_owner_argument();
[[nodiscard]] constexpr bool army_owner_matches(army::OwnerKind owner, std::int32_t filter) {
    return filter == 3 || static_cast<std::int32_t>(owner) == filter + 1;
}
void register_army_triggers(Catalog& catalog);

[[nodiscard]] std::optional<TriggerResult>
eval_army(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args);

}  // namespace pat::sim::events
