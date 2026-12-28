#pragma once

#include "pat/sim/events/effects.hpp"

namespace pat::sim::events {

// E17 §12. The remaining 1359–1369 and 2443–2459 slots stay reserved.
inline constexpr std::uint16_t kTrigHasAiArchetype = 1350;
inline constexpr std::uint16_t kTrigHasAiGoal = 1351;
inline constexpr std::uint16_t kValAiGoalUtility = 1352;
inline constexpr std::uint16_t kValAiTier = 1353;
inline constexpr std::uint16_t kTrigIsAiAgent = 1354;
inline constexpr std::uint16_t kValAiAttention = 1355;
inline constexpr std::uint16_t kValAiDifficulty = 1356;
inline constexpr std::uint16_t kTrigAiCommittedTo = 1357;
inline constexpr std::uint16_t kTrigAiMayProposeToPlayer = 1358;
inline constexpr std::uint16_t kEffSetAiTier = 2440;
inline constexpr std::uint16_t kEffAddAiGoalBias = 2441;
inline constexpr std::uint16_t kEffSetAiArchetype = 2442;

void register_ai_entries(Catalog& catalog);

[[nodiscard]] std::optional<TriggerResult>
eval_ai(const TriggerEnv& env, Scope scope, std::uint16_t code, std::span<const Word> args);

[[nodiscard]] std::optional<EffectStatus> ai_effect_commands(const EffectEnv& env,
                                                             std::uint16_t code,
                                                             Scope target,
                                                             std::span<const Word> args,
                                                             std::vector<Command>& out);

}  // namespace pat::sim::events
