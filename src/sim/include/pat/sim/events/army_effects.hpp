#pragma once
#include "pat/sim/events/effects.hpp"

namespace pat::sim::events {
inline constexpr std::uint16_t kEffSpawnInsurgents = 2410;
inline constexpr std::uint16_t kEffRaiseTroops = 2411;
inline constexpr std::uint16_t kEffDisbandTroops = 2412;
inline constexpr std::uint16_t kEffAdjustArmyMorale = 2413;
inline constexpr std::uint16_t kEffAdjustArmySupply = 2414;
inline constexpr std::uint16_t kEffKillTroops = 2415;
inline constexpr std::uint16_t kEffSetFrontState = 2416;
inline constexpr std::uint16_t kEffAdjustFrontPressure = 2417;
inline constexpr std::uint16_t kEffAdjustFrontEnemy = 2418;
inline constexpr std::uint16_t kEffSetFortress = 2419;

class Catalog;
void register_army_effects(Catalog& catalog);

[[nodiscard]] std::optional<EffectStatus> army_effect_commands(const EffectEnv&,
                                                               std::uint16_t code,
                                                               Scope target,
                                                               std::span<const Word> args,
                                                               std::vector<Command>& out);

[[nodiscard]] std::optional<EffectStatus> army_front_effects(const EffectEnv&,
                                                             std::uint16_t code,
                                                             Scope target,
                                                             std::span<const Word> args,
                                                             std::vector<Command>& out);
}  // namespace pat::sim::events
