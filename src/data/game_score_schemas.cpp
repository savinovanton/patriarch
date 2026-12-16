#include "pat/data/game_score_schemas.hpp"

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
    ObjectSchema schema{std::string(kGameRulesKind)};
    schema.required("score", Type::block(std::move(score)));
    schema.required("rules", Type::block(std::move(rules)));
    schema.required("bonus", Type::block(std::move(bonus)));
    set.add(std::move(schema));
}

}  // namespace pat::data
