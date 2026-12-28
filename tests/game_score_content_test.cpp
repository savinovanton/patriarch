#include "pat/content/game_score_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/data/game_score_schemas.hpp"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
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

std::string replace_key_commands(std::string_view replacement) {
    auto text = shipped_score_text();
    const auto start = text.find("key_commands = {");
    REQUIRE(start != std::string::npos);
    const auto end = text.find('}', start);
    REQUIRE(end != std::string::npos);
    text.replace(start, end - start + 1, replacement);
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
    CHECK(rules.key_commands == sim::game::KeyCommandRules{});
}

TEST_CASE("game score content: historical rules use default key commands") {
    const auto loaded = load_score_text(replace_key_commands(""));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().key_commands == sim::game::KeyCommandRules{});
}

TEST_CASE("game score content: explicit key commands disable omitted weights") {
    const auto loaded =
        load_score_text(replace_key_commands("key_commands = { take_loan = 1 respond_marriage = 9 }"));
    REQUIRE(loaded.has_value());
    const auto& key = loaded.value().key_commands;
    CHECK(key.set_heir == 0);
    CHECK(key.change_succession_law == 0);
    CHECK(key.disown == 0);
    CHECK(key.tonsure == 0);
    CHECK(key.press_claim == 0);
    CHECK(key.start_plot == 0);
    CHECK(key.execute_coup == 0);
    CHECK(key.denounce == 0);
    CHECK(key.set_faith_stance == 0);
    CHECK(key.take_loan == 1);
    CHECK(key.respond_marriage == 9);
    CHECK(key.assign_office == 0);
    CHECK(key.loan_min_rubles == 1000);
    CHECK(key.consequence_months == 12);
}

TEST_CASE("game score content: conspiracy decision weights") {
    const auto loaded = load_score_text(
        replace_key_commands("key_commands = { start_plot = 8 execute_coup = 10 denounce = 6 }"));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().key_commands.start_plot == 8);
    CHECK(loaded.value().key_commands.execute_coup == 10);
    CHECK(loaded.value().key_commands.denounce == 6);
}

TEST_CASE("game score content: key commands load custom thresholds") {
    const auto loaded = load_score_text(replace_key_commands(
        "key_commands = { assign_office = 8 loan_min_rubles = 4294967295 consequence_months = 120 }"));
    REQUIRE(loaded.has_value());
    const auto& key = loaded.value().key_commands;
    CHECK(key.assign_office == 8);
    CHECK(key.loan_min_rubles == std::numeric_limits<std::uint32_t>::max());
    CHECK(key.consequence_months == 120);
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
             std::pair{"set_heir = 6", "set_heir = 0"},
             std::pair{"change_succession_law = 7", "change_succession_law = 10"},
             std::pair{"respond_marriage = 5", "respond_marriage = yes"},
             std::pair{"assign_office = 3", "unknown_command = 3"},
             std::pair{"loan_min_rubles = 1000", "loan_min_rubles = 0"},
             std::pair{"loan_min_rubles = 1000", "loan_min_rubles = 4294967296"},
             std::pair{"consequence_months = 12", "consequence_months = 0"},
             std::pair{"consequence_months = 12", "consequence_months = 121"},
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
