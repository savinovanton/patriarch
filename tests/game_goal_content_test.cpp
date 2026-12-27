#include "pat/content/court_content.hpp"
#include "pat/content/game_score_content.hpp"
#include "pat/data/content_source.hpp"
#include "pat/data/game_score_schemas.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "court_fixture.hpp"

using namespace pat;

namespace {

constexpr std::string_view kGoalsFile = "balance/goals.pd";

content::GameScoreRulesResult load_goals(std::string text) {
    data::MemorySource source("goal conditions");
    source.add(std::string(kGoalsFile), std::move(text));
    data::SchemaSet schemas;
    data::add_game_score_schemas(schemas);
    auto loaded = data::load_content(source, schemas);
    if (!loaded.ok())
        return content::GameScoreRulesResult::err(std::move(loaded.errors));
    return content::build_game_score_rules(loaded.registry);
}

}  // namespace

TEST_CASE("game goal conditions: shipped rules match defaults and the qualifying court groups") {
    const auto loaded = load_goals(court_fixture::shipped_text(kGoalsFile));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().goals == sim::game::GoalRules{});

    const auto court = content::load_court_content(court_fixture::shipped_source());
    REQUIRE(court.has_value());
    std::vector<sim::court::OfficeTypeId> eligible;
    for (const auto& office : court.value().rules.offices) {
        if (office.group == sim::OfficeGroup::Military || office.group == sim::OfficeGroup::Chancery ||
            office.group == sim::OfficeGroup::Favourite) {
            eligible.push_back(office.slot);
        }
    }
    std::sort(eligible.begin(), eligible.end());
    CHECK(loaded.value().goals.offices == eligible);
}

TEST_CASE("game goal conditions: omitted rules retain defaults") {
    auto text = court_fixture::shipped_text(kGoalsFile);
    const auto start = text.find("    goals = {");
    const auto end = text.rfind('}');
    REQUIRE(start < end);
    text.erase(start, end - start);
    const auto loaded = load_goals(std::move(text));
    REQUIRE(loaded.has_value());
    CHECK(loaded.value().goals == sim::game::GoalRules{});
}

TEST_CASE("game goal conditions: explicit rules override every default") {
    auto text = court_fixture::shipped_text(kGoalsFile);
    for (const auto& change : {
             std::pair{"1723.01.01", "1724.02.29"},
             std::pair{"max_phase = 1", "max_phase = 3"},
             std::pair{"min_stability = 55", "min_stability = 0"},
             std::pair{"lawful_line = yes", "lawful_line = no"},
             std::pair{"[ 8, 9, 10, 11, 13 ]", "[ 63, 1 ]"},
             std::pair{"hold_months = 12", "hold_months = 13"},
             std::pair{"rank = 1", "rank = 3"},
             std::pair{"snapshots = 2", "snapshots = 1"},
             std::pair{"not_before = 1713", "not_before = 1715"},
             std::pair{"hold_months = 6", "hold_months = 10"},
             std::pair{"change_lock_months = 60", "change_lock_months = 0"},
             std::pair{"failed_free_change = yes", "failed_free_change = no"},
             std::pair{"1780.01.01", "1790.01.01"},
         }) {
        court_fixture::replace_once(text, change.first, change.second);
    }
    const auto loaded = load_goals(std::move(text));
    INFO((loaded ? std::string{} : content::format_errors(loaded.error())));
    REQUIRE(loaded.has_value());
    const auto& goals = loaded.value().goals;
    CHECK(goals.survive_deadline == sim::Date::from_ymd(1724, 2, 29));
    CHECK(goals.max_phase == 3);
    CHECK(goals.min_stability == 0);
    CHECK_FALSE(goals.lawful_line);
    const std::vector<sim::court::OfficeTypeId> slots{1, 63};
    CHECK(goals.offices == slots);
    CHECK(goals.office_months == 13);
    CHECK(goals.score_rank == 3);
    CHECK(goals.score_snapshots == 1);
    CHECK(goals.score_not_before == 1715);
    CHECK(goals.throne_months == 10);
    CHECK(goals.change_lock_months == 0);
    CHECK_FALSE(goals.failed_free_change);
    CHECK(goals.end_date == sim::Date::from_ymd(1790, 1, 1));
}

TEST_CASE("game goal conditions: malformed conditions report file and position") {
    for (const auto& change : {
             std::pair{"1723.01.01", "1723.02.29"},
             std::pair{"max_phase = 1", "max_phase = 4"},
             std::pair{"min_stability = 55", "min_stability = 101"},
             std::pair{"lawful_line = yes", "lawful_line = 1"},
             std::pair{"[ 8, 9, 10, 11, 13 ]", "[]"},
             std::pair{"[ 8, 9, 10, 11, 13 ]", "[ 0 ]"},
             std::pair{"[ 8, 9, 10, 11, 13 ]", "[ 64 ]"},
             std::pair{"[ 8, 9, 10, 11, 13 ]", "[ 8, 8 ]"},
             std::pair{"hold_months = 12", "hold_months = 0"},
             std::pair{"rank = 1", "rank = 0"},
             std::pair{"snapshots = 2", "snapshots = 256"},
             std::pair{"not_before = 1713", "not_before = 1781"},
             std::pair{"hold_months = 6", "hold_months = 65536"},
             std::pair{"change_lock_months = 60", "change_lock_months = -1"},
             std::pair{"failed_free_change = yes", ""},
             std::pair{"1780.01.01", "1722.01.01"},
             std::pair{"goals = {", "goals = { sandbox = {}"},
             std::pair{"goals = {", "goals = {} goals = {"},
         }) {
        INFO(change.first << " -> " << change.second);
        auto text = court_fixture::shipped_text(kGoalsFile);
        court_fixture::replace_once(text, change.first, change.second);
        const auto loaded = load_goals(std::move(text));
        REQUIRE_FALSE(loaded.has_value());
        REQUIRE_FALSE(loaded.error().empty());
        CHECK(loaded.error().front().file == kGoalsFile);
        CHECK(loaded.error().front().diagnostic.pos.line > 0);
        CHECK(loaded.error().front().diagnostic.pos.column > 0);
    }
}
