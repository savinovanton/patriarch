#pragma once

#include "pat/content/load_errors.hpp"
#include "pat/core/result.hpp"
#include "pat/sim/game/score.hpp"

namespace pat::content {

using GameScoreRulesResult = core::Result<sim::game::GameRules, std::vector<data::LoadError>>;

/// Reads the schema-checked game_rules "main" object; goal progression belongs to game.goals.
[[nodiscard]] GameScoreRulesResult build_game_score_rules(const data::ContentRegistry& registry);

}  // namespace pat::content
