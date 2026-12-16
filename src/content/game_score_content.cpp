#include "pat/content/game_score_content.hpp"

#include "pat/data/game_score_schemas.hpp"
#include "pat/sim/game/query.hpp"

#include <array>
#include <string_view>

#include "typed_accessors.hpp"

namespace pat::content {

GameScoreRulesResult build_game_score_rules(const data::ContentRegistry& registry) {
    ErrorSink errors(registry);
    const auto* object = errors.single_object(data::kGameRulesKind);
    if (object == nullptr)
        return GameScoreRulesResult::err(errors.take());
    if (object->object.id != "main")
        errors.fail(*object, object->object.pos, "game_rules must have the name 'main'");
    sim::game::GameRules rules;
    const auto& body = object->object.body;
    const auto& score = *detail::block_of(body, "score");
    rules.wealth_rubles = detail::i32_of(score, "wealth_rubles");
    rules.development = detail::i32_of(score, "development");
    rules.honor_divisor = detail::i32_of(score, "honor_divisor");
    rules.prestige_divisor = detail::i32_of(score, "prestige_divisor");
    rules.office = detail::i32_of(score, "office");
    rules.living = detail::i32_of(score, "living");
    rules.heir = detail::i32_of(score, "heir");
    rules.influence = detail::i32_of(score, "influence");
    rules.church_center = detail::i32_of(score, "church_center");
    rules.church_divisor = detail::i32_of(score, "church_divisor");
    const auto& factors = *detail::block_of(body, "rules");
    rules.change_factor_pm = detail::i32_of(factors, "change_factor_pm");
    rules.secondary_bonus_pm = detail::i32_of(factors, "secondary_bonus_pm");
    const auto& bonus = *detail::block_of(body, "bonus");
    for (std::size_t i = 1; i < rules.bonus.size(); ++i)
        rules.bonus[i] = detail::i32_of(bonus, sim::game::goal_key(static_cast<sim::game::Goal>(i)));
    if (!errors.empty())
        return GameScoreRulesResult::err(errors.take());
    return GameScoreRulesResult::ok(rules);
}

}  // namespace pat::content
