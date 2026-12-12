#pragma once

#include "pat/sim/events/effects.hpp"

namespace pat::sim::events {

inline constexpr std::uint16_t kValFavor = 1205;
inline constexpr std::uint16_t kEffAdjustFavor = 2302;

void register_court_entries(Catalog& catalog);

[[nodiscard]] TriggerResult eval_favor(const World& world, Scope scope);

[[nodiscard]] EffectStatus
adjust_favor_effect(const World& world, Scope target, std::span<const Word> args, std::vector<Command>& out);

}  // namespace pat::sim::events
