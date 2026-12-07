#pragma once

#include "pat/sim/entity_ids.hpp"

#include <cstdint>

// Who plays a house (E17-T02, docs/dev/ai-model.md section 5.2). A public header of sim that does not depend
// on the insides of the AI: the temporary AIs of the domains (marriage matchmaker, court.ai,
// crisis.ai_stance, army.ai) ask `is_ai_managed` and skip the houses a dynasty agent plays (finding F4,
// F11...F13). The state itself lives in the World (pat/sim/ai/tables.hpp); the numbers are stable (the save
// stores them, E17-T03).

namespace pat::sim {

class World;

/// 0 is "no row": the player of an ordinary game and every house outside the scenario of agents.
enum class HouseAiMode : std::uint8_t {
    None = 0,
    Player = 1,      ///< an explicit mark of the player's house (the dev window); does nothing
    Autopilot = 2,   ///< the player's house in AI-only / dev (allow_player_autopilot); acts as Agent
    Agent = 3,       ///< every other house of the scenario (the full agent)
    Background = 4,  ///< houses without an agent in the stress profile; the temporary AIs of the domains
};
inline constexpr std::uint8_t kLastHouseAiMode = 4;

/// The mode of a house; HouseAiMode::None without an agent row or while the AI is not enabled.
[[nodiscard]] HouseAiMode house_ai_mode(const World& world, DynastyId house) noexcept;

/// True when the AI is enabled and the mode of the house is Autopilot or Agent: the temporary AIs of the
/// domains stand aside (false in a world without the AI, so nothing changes there).
[[nodiscard]] bool is_ai_managed(const World& world, DynastyId house) noexcept;

}  // namespace pat::sim
