#include "pat/sim/ai/rules.hpp"
#include "pat/sim/events/ai.hpp"

namespace pat::sim::events {

void register_ai_entries(Catalog& c) {
    constexpr ScopeMask kD = scope_bit(ScopeKind::Dynasty);
    constexpr ScopeMask kR = scope_bit(ScopeKind::Realm);
    const std::vector<std::string> goals(ai::kGoalKeys.begin(), ai::kGoalKeys.end());
    const std::vector<std::string> archetypes(ai::kArchetypeKeys.begin(), ai::kArchetypeKeys.end());
    add_predicate(c,
                  kTrigHasAiArchetype,
                  "has_ai_archetype",
                  kD,
                  "has_ai_archetype = ambitious",
                  {arg_enum("archetype", archetypes)});
    add_predicate(
        c, kTrigHasAiGoal, "has_ai_goal", kD, "has_ai_goal = gain_office", {arg_enum("goal", goals)});
    add_value(c, kValAiGoalUtility, "ai_goal_utility", kD, "ai_goal_utility.gain_office >= 200", {}, goals);
    add_value(c, kValAiTier, "ai_tier", kD, "ai_tier = 1");
    add_predicate(c, kTrigIsAiAgent, "is_ai_agent", kD, "is_ai_agent = yes");
    add_value(c, kValAiAttention, "ai_attention", kD, "ai_attention >= 3");
    add_value(c, kValAiDifficulty, "ai_difficulty", kR, "ai_difficulty = 2");
    add_predicate(c,
                  kTrigAiCommittedTo,
                  "ai_committed_to",
                  kD,
                  "ai_committed_to = secure_line",
                  {arg_enum("goal", goals)});
    add_predicate(
        c, kTrigAiMayProposeToPlayer, "ai_may_propose_to_player", kR, "ai_may_propose_to_player = yes");
    add_effect(c,
               kEffSetAiTier,
               "set_ai_tier",
               kD,
               "set_ai_tier = { tier = 1 days = 90 }",
               {arg_number("tier"), arg_number("days")});
    add_effect(c,
               kEffAddAiGoalBias,
               "add_ai_goal_bias",
               kD,
               "add_ai_goal_bias = { goal = gain_office value = 200 days = 180 }",
               {arg_enum("goal", goals), arg_number("value"), arg_number("days")});
    add_effect(c,
               kEffSetAiArchetype,
               "set_ai_archetype",
               kD,
               "set_ai_archetype = ambitious",
               {arg_enum("archetype", archetypes)});
}

}  // namespace pat::sim::events
