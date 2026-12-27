#pragma once

#include "pat/sim/events/effects.hpp"

namespace pat::sim::events {

// E12 §10.2. The preceding 1260–1269 block belongs to influence.
inline constexpr std::uint16_t kValStability = 1270;
inline constexpr std::uint16_t kValStabilityComponent = 1271;
inline constexpr std::uint16_t kValCrisisPhase = 1272;
inline constexpr std::uint16_t kValEmperorHealthStage = 1273;
inline constexpr std::uint16_t kTrigThroneVacant = 1274;
inline constexpr std::uint16_t kTrigIsEmperor = 1275;
inline constexpr std::uint16_t kTrigHoldsThrone = 1276;
inline constexpr std::uint16_t kValClaimStrength = 1277;
inline constexpr std::uint16_t kTrigHasClaim = 1278;
inline constexpr std::uint16_t kValSuspicion = 1279;
inline constexpr std::uint16_t kTrigInPlot = 1280;
inline constexpr std::uint16_t kValPlotStrength = 1281;
inline constexpr std::uint16_t kTrigPlotKnown = 1282;
inline constexpr std::uint16_t kValGuardControl = 1283;
inline constexpr std::uint16_t kValEmperorAuthority = 1284;
inline constexpr std::uint16_t kValStance = 1285;
inline constexpr std::uint16_t kValInterregnumDaysLeft = 1286;
inline constexpr std::uint16_t kEffAdjustSuspicion = 2360;
inline constexpr std::uint16_t kEffAdjustRealm = 2361;
inline constexpr std::uint16_t kEffSetRealmFlag = 2362;
inline constexpr std::uint16_t kEffAdjustGuardControl = 2363;
inline constexpr std::uint16_t kEffStartPlot = 2364;
inline constexpr std::uint16_t kEffJoinPlot = 2365;
inline constexpr std::uint16_t kEffPressClaim = 2366;
inline constexpr std::uint16_t kEffTransferThrone = 2367;
inline constexpr std::uint16_t kEffDesignateHeir = 2368;

void register_crisis_entries(Catalog& catalog);

/// Pure world queries. Optional rules use the same installed content as the crisis systems.
[[nodiscard]] std::optional<TriggerResult>
eval_crisis(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args);

/// Translate into ordinary commands. Validation and state changes belong to the simulation.
[[nodiscard]] std::optional<EffectStatus> crisis_effect_commands(const EffectEnv& env,
                                                                 std::uint16_t code,
                                                                 Scope target,
                                                                 std::span<const Word> args,
                                                                 std::vector<Command>& out);

}  // namespace pat::sim::events
