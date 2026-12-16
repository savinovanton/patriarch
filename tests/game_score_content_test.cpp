#include "pat/content/game_score_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/data/game_score_schemas.hpp"

#include <doctest/doctest.h>

#include <string>
#include <utility>

using namespace pat;

namespace {

std::string shipped_score_text() {
    const data::DirectorySource source{std::string(PATRIARCH_DATA_DIR)};
    const auto text = source.read_file("balance/goals.pd");
    REQUIRE(text.has_value());
    return text.value();
}

content::GameScoreRulesResult load_score_text(std::string text) {
    data::MemorySource source("score-test");
    source.add("balance/goals.pd", std::move(text));
    data::SchemaSet schemas;
    data::add_game_score_schemas(schemas);
    auto loaded = data::load_content(source, schemas);
    if (!loaded.ok())
        return content::GameScoreRulesResult::err(std::move(loaded.errors));
    return content::build_game_score_rules(loaded.registry);
}

std::string replace_score_text(std::string_view from, std::string_view to) {
    auto text = shipped_score_text();
    const auto pos = text.find(from);
    REQUIRE(pos != std::string::npos);
    text.replace(pos, from.size(), to);
    return text;
}

}  // namespace

TEST_CASE("game score content: shipped rules match the score model") {
    const auto loaded = load_score_text(shipped_score_text());
    INFO((loaded ? std::string{} : content::format_errors(loaded.error())));
    REQUIRE(loaded.has_value());
    const auto& rules = loaded.value();
    CHECK(rules.wealth_rubles == 100);
    CHECK(rules.development == 20);
    CHECK(rules.honor_divisor == 10);
    CHECK(rules.prestige_divisor == 5);
    CHECK(rules.office == 20);
    CHECK(rules.living == 10);
    CHECK(rules.heir == 20);
    CHECK(rules.influence == 1);
    CHECK(rules.church_center == 50);
    CHECK(rules.church_divisor == 2);
    CHECK(rules.change_factor_pm == 900);
    CHECK(rules.secondary_bonus_pm == 400);
    REQUIRE(rules.bonus.size() == 6);
    CHECK(rules.bonus[0] == 0);
    CHECK(rules.bonus[1] == 500);
    CHECK(rules.bonus[2] == 500);
    CHECK(rules.bonus[3] == 500);
    CHECK(rules.bonus[4] == 1000);
    CHECK(rules.bonus[5] == 0);
}

TEST_CASE("game score content: malformed fields and ranges report source positions") {
    for (const auto& change : {
             std::pair{"wealth_rubles = 100", "wealth_rubles = 0"},
             std::pair{"honor_divisor = 10", "honor_divisor = 10001"},
             std::pair{"development = 20", "development = -1"},
             std::pair{"living = 10", "living = 10001"},
             std::pair{"church_center = 50", "church_center = 101"},
             std::pair{"change_factor_pm = 900", "change_factor_pm = 1001"},
             std::pair{"secondary_bonus_pm = 400", "secondary_bonus_pm = -1"},
             std::pair{"survive = 500", "survive = 1000001"},
             std::pair{"sandbox = 0", "sandbox = 1"},
             std::pair{"heir = 20", "heir = yes"},
             std::pair{"influence = 1", "unknown_weight = 1"},
             std::pair{"heir = 20", "heir = 20 heir = 30"},
             std::pair{"format_version = 1", "format_version = 2"},
         }) {
        INFO(change.first);
        const auto loaded = load_score_text(replace_score_text(change.first, change.second));
        REQUIRE_FALSE(loaded.has_value());
        REQUIRE_FALSE(loaded.error().empty());
        CHECK(loaded.error().front().file == "balance/goals.pd");
        CHECK(loaded.error().front().diagnostic.pos.line > 0);
    }
}

TEST_CASE("game score content: inclusive bounds are accepted") {
    for (const auto& change : {
             std::pair{"wealth_rubles = 100", "wealth_rubles = 1"},
             std::pair{"church_divisor = 2", "church_divisor = 10000"},
             std::pair{"development = 20", "development = 0"},
             std::pair{"living = 10", "living = 10000"},
             std::pair{"church_center = 50", "church_center = 0"},
             std::pair{"church_center = 50", "church_center = 100"},
             std::pair{"change_factor_pm = 900", "change_factor_pm = 0"},
             std::pair{"secondary_bonus_pm = 400", "secondary_bonus_pm = 1000"},
             std::pair{"survive = 500", "survive = 1000000"},
             std::pair{"throne = 1000", "throne = 0"},
         }) {
        INFO(change.first);
        const auto loaded = load_score_text(replace_score_text(change.first, change.second));
        INFO((loaded ? std::string{} : content::format_errors(loaded.error())));
        CHECK(loaded.has_value());
    }
}

TEST_CASE("game score content: singleton and required blocks are enforced") {
    CHECK_FALSE(load_score_text("format_version = 1\n").has_value());
    CHECK_FALSE(load_score_text(replace_score_text("\"main\"", "\"other\"")).has_value());
    CHECK_FALSE(load_score_text(replace_score_text("score = {", "extra = {")).has_value());
    CHECK_FALSE(load_score_text(replace_score_text("bonus = {", "extra = {")).has_value());
    auto text = shipped_score_text();
    const auto object = text.substr(text.find("game_rules"));
    text += object;
    CHECK_FALSE(load_score_text(std::move(text)).has_value());
}
