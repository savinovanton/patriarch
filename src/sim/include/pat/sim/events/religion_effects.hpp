#pragma once

#include "pat/sim/events/effects.hpp"

namespace pat::sim::events {
inline constexpr std::uint16_t kEffSetFaithStance = 2490;
inline constexpr std::uint16_t kEffAddChurchFavor = 2491;
inline constexpr std::uint16_t kEffAdjustChurchState = 2492;
inline constexpr std::uint16_t kEffSetChurchPolicy = 2493;
inline constexpr std::uint16_t kEffAddFaithShare = 2494;
inline constexpr std::uint16_t kEffSetChurchHead = 2495;
inline constexpr std::uint16_t kEffOpenChurchCouncil = 2496;
inline constexpr std::uint16_t kEffAddCouncilSupport = 2497;

class Catalog;
void register_religion_effects(Catalog& catalog);

[[nodiscard]] std::optional<EffectStatus> religion_effect_commands(const EffectEnv&,
                                                                   std::uint16_t code,
                                                                   Scope target,
                                                                   std::span<const Word> args,
                                                                   std::vector<Command>& out);
}  // namespace pat::sim::events
