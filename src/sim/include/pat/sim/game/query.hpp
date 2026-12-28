#pragma once

#include "pat/sim/entity_ids.hpp"
#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <cstdint>
#include <string_view>

// Read-only view of the game state for the neighbours that must not know the tables (E11 triggers,
// E13 save summary, E17 agents, the UI bridges): docs/dev/game-start-model.md section 3. Every function
// is a pure read of the World; a world without a game (the observer) answers "nobody plays".

namespace pat::sim::game {

/// True once a GameSetup exists.
[[nodiscard]] bool has_game(const World& world) noexcept;

/// The dynasty of the player; an invalid id without a game.
[[nodiscard]] DynastyId player_dynasty(const World& world) noexcept;

/// True when `dynasty` is the player's.
[[nodiscard]] bool is_player(const World& world, DynastyId dynasty) noexcept;

/// GameStatus::None without a game.
[[nodiscard]] GameStatus game_status(const World& world) noexcept;

/// An ending interrupts play exactly once. A sandbox keeps its previous result across saves,
/// so crossing the calendar deadline is a separate edge even after a victory.
[[nodiscard]] bool reached_game_end(GameStatus before, std::uint8_t flags, const Setup& after) noexcept;

/// The goal of a slot (kPrimarySlot, kSecondarySlot); nullptr when the slot has none.
[[nodiscard]] const GoalRow* goal(const World& world, std::uint8_t slot) noexcept;

/// Progress of the goal of a slot in millionths; 0 without one.
[[nodiscard]] std::uint32_t goal_progress_ppm(const World& world, std::uint8_t slot) noexcept;

/// The data key of a goal in goals.pd and the save summary (section 8.1): "survive", "office", "score",
/// "throne", "sandbox"; empty for a number outside the five goals of M1.
[[nodiscard]] std::string_view goal_key(Goal goal) noexcept;

/// True when the player's house was founded in the game (kGameFounded).
[[nodiscard]] bool founded_house(const World& world) noexcept;

/// The texts of a founded house; nullptr for any other.
[[nodiscard]] const CustomTexts* custom_texts(const World& world) noexcept;

}  // namespace pat::sim::game
