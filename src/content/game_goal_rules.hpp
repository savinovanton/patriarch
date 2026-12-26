#pragma once

namespace pat::data {
struct ContentObject;
}

namespace pat::sim::game {
struct GoalRules;
}

namespace pat::content {

class ErrorSink;

void read_goal_conditions(const data::ContentObject& object, ErrorSink& errors, sim::game::GoalRules& out);

}  // namespace pat::content
