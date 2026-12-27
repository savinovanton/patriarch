#pragma once

namespace pat::data {

class ObjectSchema;

/// Adds the optional campaign goal conditions to game_rules.
void add_goal_conditions(ObjectSchema& game_rules);

}  // namespace pat::data
