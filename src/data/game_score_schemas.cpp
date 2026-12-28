#include "pat/data/game_score_schemas.hpp"

#include "pat/data/game_goal_schema.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace pat::data {

void add_game_score_schemas(SchemaSet& set) {
    ObjectSchema score;
    for (const char* name : {"wealth_rubles", "honor_divisor", "prestige_divisor", "church_divisor"})
        score.required(name, Type::integer(1, 10000));
    for (const char* name : {"development", "office", "living", "heir", "influence"})
        score.required(name, Type::integer(0, 10000));
    score.required("church_center", Type::integer(0, 100));
    ObjectSchema rules;
    rules.required("change_factor_pm", Type::integer(0, 1000));
    rules.required("secondary_bonus_pm", Type::integer(0, 1000));
    ObjectSchema bonus;
    for (const char* name : {"survive", "office", "score", "throne"})
        bonus.required(name, Type::integer(0, 1000000));
    bonus.required("sandbox", Type::integer(0, 0));
    ObjectSchema key_commands;
    for (const char* name : {"change_goal",
                             "set_heir",
                             "change_succession_law",
                             "disown",
                             "tonsure",
                             "press_claim",
                             "start_plot",
                             "denounce",
                             "set_faith_stance",
                             "take_loan",
                             "respond_marriage",
                             "assign_office"})
        key_commands.optional(name, Type::integer(1, 9));
    key_commands.optional("execute_coup", Type::integer(1, 10));
    key_commands.optional("loan_min_rubles", Type::integer(1, std::numeric_limits<std::uint32_t>::max()));
    key_commands.optional("consequence_months", Type::integer(1, 120));
    ObjectSchema schema{std::string(kGameRulesKind)};
    schema.required("score", Type::block(std::move(score)));
    schema.required("rules", Type::block(std::move(rules)));
    schema.required("bonus", Type::block(std::move(bonus)));
    schema.optional("key_commands", Type::block(std::move(key_commands)));
    add_goal_conditions(schema);
    set.add(std::move(schema));
}

}  // namespace pat::data
