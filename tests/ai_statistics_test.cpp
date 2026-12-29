#include "pat/core/json_reader.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "ai_statistics.hpp"

namespace {
using namespace pat::simcli;
using pat::core::JsonValue;

struct StatisticsFixture {
    AiOnlyOptions options;
    std::vector<CampaignRecord> worlds;

    StatisticsFixture() {
        options.seeds = 8;
        options.years = 20;
        options.autopilot = true;
        options.check_limits = true;
        for (std::uint64_t seed = 1; seed <= 8; ++seed) {
            CampaignRecord world;
            world.seed = seed;
            world.days = 7305;
            world.command_hash = seed;
            world.commands = 1000;
            world.passes = 100;
            world.partial = 10;
            world.race_rejected = 20;
            world.wu = 1000;
            world.wu_available = 1000;
            world.player_proposals = 4;
            world.player_inbox_peak = 2;
            for (std::uint32_t id = 0; id < 4; ++id) {
                HouseRecord house;
                house.id = id;
                house.key = "house_" + std::to_string(id);
                house.scored = true;
                house.balance_cohort = true;
                house.honor_start = 100;
                house.honor_end = 100;
                house.commands = 70;
                house.domains = {10, 20, 0, 40, 0, 0};
                world.houses.push_back(house);
            }
            worlds.push_back(world);
        }
    }

    JsonValue json() const {
        const auto report = render_ai_only(options, worlds);
        const auto parsed = pat::core::parse_json(report.text);
        REQUIRE(parsed.has_value());
        return parsed.value();
    }
};

const JsonValue& metric(const JsonValue& root, std::string_view name) {
    const auto* metrics = root.find("metrics");
    REQUIRE(metrics != nullptr);
    for (const auto& item : metrics->items) {
        const auto* key = item.find("metric");
        if (key != nullptr && key->text == name)
            return item;
    }
    FAIL("missing metric");
    return root;
}

bool violation_contains(const AiOnlyReport& report, std::string_view text) {
    return std::any_of(report.violations.begin(), report.violations.end(), [text](const auto& violation) {
        return violation.find(text) != std::string::npos;
    });
}

TEST_CASE("ai statistics: final loan and tax orders count without extending the campaign") {
    HouseRecord record;
    record.tax_start = record.tax_end = 1;
    record.observe_finances(2, 300, true);
    record.observe_finances(3, 500, false);
    CHECK(record.tax_raises == 2);
    CHECK(record.tax_end == 3);
    CHECK(record.tax_days_above_start == 1);
    CHECK(record.debt_peak_kop == 500);
    CHECK(record.debt_end_kop == 500);
}

TEST_CASE("ai statistics: estate turnover, policy, credit and incidents stay separate by house") {
    StatisticsFixture f;
    auto& house = f.worlds.front().houses.front();
    house.estate_income_first_year_kop = 1'250'010;
    house.estate_income_last_year_kop = -93;
    house.estate_slots_first_year = 24;
    house.estate_slots_last_year = 12;
    house.debt_peak_kop = 5'000'000'000LL;
    house.debt_end_kop = 123;
    house.tax_start = 1;
    house.tax_end = 2;
    house.tax_raises = 2;
    house.tax_cuts = 1;
    house.tax_days_above_start = 42;
    house.riots = 3;
    house.riots_above_start_tax = 1;
    house.uprisings = 2;
    const auto root = f.json();
    const auto& houses = root.find("worlds")->items.front().find("houses")->items;
    REQUIRE(houses.size() == 4);
    const auto& row = houses.front();
    CHECK(row.find("estate_income_first_year_kop")->as_i64() == 1'250'010);
    CHECK(row.find("estate_income_last_year_kop")->as_i64() == -93);
    CHECK(row.find("estate_slots_first_year")->as_i64() == 24);
    CHECK(row.find("estate_slots_last_year")->as_i64() == 12);
    CHECK(row.find("debt_peak_kop")->as_i64() == 5'000'000'000LL);
    CHECK(row.find("debt_end_kop")->as_i64() == 123);
    CHECK(row.find("tax_raises")->as_i64() == 2);
    CHECK(row.find("tax_cuts")->as_i64() == 1);
    CHECK(row.find("tax_days_above_start")->as_i64() == 42);
    CHECK(row.find("riots")->as_i64() == 3);
    CHECK(row.find("riots_above_start_tax")->as_i64() == 1);
    CHECK(row.find("uprisings")->as_i64() == 2);
    CHECK(houses.at(1).find("debt_peak_kop")->as_i64() == 0);
    f.options.csv = true;
    const auto csv = render_ai_only(f.options, f.worlds);
    CHECK(csv.text.find("estate_income_last_year_kop") != std::string::npos);
    CHECK(csv.text.find("5000000000") != std::string::npos);
}

TEST_CASE("ai statistics: exact acceptance boundaries and deterministic order") {
    StatisticsFixture f;
    const auto first = render_ai_only(f.options, f.worlds);
    CHECK(first.violations.empty());
    CHECK(first.text == render_ai_only(f.options, f.worlds).text);
    std::reverse(f.worlds.begin(), f.worlds.end());
    for (auto& world : f.worlds)
        std::reverse(world.houses.begin(), world.houses.end());
    CHECK(first.text == render_ai_only(f.options, f.worlds).text);

    const auto root = f.json();
    CHECK(root.find("seeds")->as_i64() == 8);
    CHECK(root.find("years")->as_i64() == 20);
    CHECK(root.find("worlds")->items[0].find("commands")->as_i64() == 1000);
    CHECK(root.find("worlds")->items[0].find("command_hash")->text == "0000000000000001");
    CHECK(metric(root, "race_rejected_ratio").find("status")->text == "pass");
    CHECK(metric(root, "partial_pass_ratio").find("status")->text == "pass");
    CHECK(metric(root, "family_per_house_year").find("numerator")->as_i64() == 320);
    CHECK(metric(root, "family_per_house_year").find("denominator")->as_i64() == 640);

    f.worlds[0].command_hash += 1;
    CHECK(first.text != render_ai_only(f.options, f.worlds).text);
}

TEST_CASE("ai statistics: unscored landless houses remain detailed and never dilute balance") {
    StatisticsFixture f;
    const auto before = f.json();
    HouseRecord landless;
    landless.id = 99;
    landless.key = "landless,\"quoted\"\nkey";
    landless.domains = {4000, 4000, 4000, 4000, 4000, 4000};
    landless.honor_end = 10000;
    landless.bankrupt_years = 20;
    landless.extinct_day = 1;
    f.worlds[0].houses.push_back(landless);
    const auto after = f.json();
    CHECK(after.find("aggregate")->find("scored_houses")->as_i64() == 32);
    CHECK(after.find("aggregate")->find("family")->as_i64() ==
          before.find("aggregate")->find("family")->as_i64());
    CHECK(metric(after, "bankrupt_house_year_ratio").find("numerator")->as_i64() == 0);
    CHECK(metric(after, "extinct_house_ratio").find("numerator")->as_i64() == 0);
    const auto& detail = after.find("worlds")->items[0].find("houses")->items.back();
    CHECK(detail.find("key")->text == landless.key);
    CHECK(detail.find("scored")->boolean == false);
    CHECK(detail.find("commanded_domains")->as_i64() == 6);
    CHECK(detail.find("other")->as_i64() == 4000);
    CHECK(render_ai_only(f.options, f.worlds).violations.empty());

    f.options.csv = true;
    const auto csv = render_ai_only(f.options, f.worlds).text;
    CHECK(csv.starts_with("record,seed,house,metric,field,value\n"));
    CHECK(csv.find("world,1,,,command_hash,0000000000000001\n") != std::string::npos);
    CHECK(csv.find("house,1,99,,commanded_domains,6\n") != std::string::npos);
    CHECK(csv.find("house,1,99,,key,\"landless,\"\"quoted\"\"\nkey\"\n") != std::string::npos);
}

TEST_CASE("ai statistics: six scored M1 houses calibrate on four and retain small-house stalls") {
    StatisticsFixture f;
    const auto before = f.json();
    for (auto& world : f.worlds) {
        for (std::uint32_t id : {99U, 100U}) {
            HouseRecord small;
            small.id = id;
            small.key = "small_" + std::to_string(id);
            small.scored = true;
            small.commands = 24'000;
            small.domains.fill(4000);
            small.honor_end = 10'000;
            small.bankrupt_years = 20;
            small.extinct_day = 1;
            world.houses.push_back(small);
        }
    }
    const auto after = f.json();
    const auto& aggregate = *after.find("aggregate");
    CHECK(aggregate.find("balance_sample_valid")->boolean);
    CHECK(aggregate.find("managed_houses")->as_i64() == 48);
    CHECK(aggregate.find("scored_houses")->as_i64() == 48);
    CHECK(aggregate.find("scored_house_years")->as_i64() == 960);
    CHECK(aggregate.find("calibration_houses")->as_i64() == 32);
    CHECK(aggregate.find("calibration_house_years")->as_i64() == 640);
    CHECK(aggregate.find("additional_houses")->as_i64() == 16);
    CHECK(aggregate.find("additional_commands")->as_i64() == 384'000);
    CHECK(aggregate.find("additional_family")->as_i64() == 64'000);
    CHECK(metric(after, "family_per_house_year").find("scope")->text == "calibration_houses");
    CHECK(metric(after, "family_per_house_year").find("numerator")->as_i64() ==
          metric(before, "family_per_house_year").find("numerator")->as_i64());
    CHECK(metric(after, "family_per_house_year").find("denominator")->as_i64() == 640);
    CHECK(metric(after, "strongest_honor_share").find("status")->text == "pass");
    CHECK(metric(after, "extinct_house_ratio").find("numerator")->as_i64() == 0);
    CHECK(metric(after, "bankrupt_house_year_ratio").find("numerator")->as_i64() == 0);
    CHECK(render_ai_only(f.options, f.worlds).violations.empty());

    auto& stalled = f.worlds.front().houses.at(4);
    stalled.extinct_day = -1;
    stalled.stalled = 1;
    stalled.longest_idle_days = 190;
    const auto report = render_ai_only(f.options, f.worlds);
    CHECK(violation_contains(report, "seed 1 house 99: stalls outside limit"));
    const auto failed = f.json();
    CHECK(metric(failed, "stalls").find("scope")->text == "all_managed_houses");
    CHECK(metric(failed, "stalls").find("numerator")->as_i64() == 1);
    CHECK(failed.find("aggregate")->find("additional_stalls")->as_i64() == 1);
    CHECK(failed.find("aggregate")->find("additional_longest_idle_days")->as_i64() == 190);
    const auto& detail = failed.find("worlds")->items.front().find("houses")->items.at(4);
    CHECK(detail.find("scored")->boolean);
    CHECK_FALSE(detail.find("balance_cohort")->boolean);
    CHECK(detail.find("commands")->as_i64() == 24'000);
    CHECK(detail.find("longest_idle_days")->as_i64() == 190);

    f.options.csv = true;
    const auto csv = render_ai_only(f.options, f.worlds).text;
    CHECK(csv.find("house,1,99,,balance_cohort,false\n") != std::string::npos);
    CHECK(csv.find("house,1,99,,longest_idle_days,190\n") != std::string::npos);
    CHECK(csv.find("aggregate,,,,additional_stalls,1\n") != std::string::npos);
}

TEST_CASE("ai statistics: strict ratio limits fail immediately above inclusive bounds") {
    StatisticsFixture f;
    SUBCASE("race ratio") {
        f.worlds[0].race_rejected += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "race_rejected_ratio"));
    }
    SUBCASE("partial pass ratio") {
        f.worlds[0].partial += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "partial_pass_ratio"));
    }
    SUBCASE("zero emission invariant") {
        f.worlds[0].emit_rejected = 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "emit_rejected"));
    }
    SUBCASE("per-day work quota") {
        f.worlds[0].over_budget = 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "over_budget_days"));
    }
    SUBCASE("total work quota") {
        f.worlds[0].wu += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "above available quota"));
    }
    SUBCASE("unscored house stall is still an invariant failure") {
        HouseRecord unscored;
        unscored.id = 99;
        unscored.stalled = 1;
        f.worlds[0].houses.push_back(unscored);
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "stalls"));
    }
    SUBCASE("inbox cap") {
        f.worlds[0].player_inbox_peak = 3;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "player_inbox_peak"));
    }
}

TEST_CASE("ai statistics: rational balance limits use initial calibration house years") {
    StatisticsFixture f;
    SUBCASE("domain lower bound") {
        f.worlds[0].houses[0].domains[0] -= 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "family_per_house_year"));
    }
    SUBCASE("domain upper bound") {
        for (auto& world : f.worlds) {
            for (auto& house : world.houses)
                house.domains[0] = 60;
        }
        CHECK(render_ai_only(f.options, f.worlds).violations.empty());
        f.worlds[0].houses[0].domains[0] += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "family_per_house_year"));
    }
    SUBCASE("extinction percentage") {
        for (auto& house : f.worlds[0].houses)
            house.extinct_day = 1;
        CHECK(render_ai_only(f.options, f.worlds).violations.empty());
        f.worlds[1].houses[0].extinct_day = 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "extinct_house_ratio"));
    }
    SUBCASE("bankruptcy percentage") {
        f.worlds[0].houses[0].bankrupt_years = 20;
        f.worlds[0].houses[1].bankrupt_years = 12;
        CHECK(render_ai_only(f.options, f.worlds).violations.empty());
        f.worlds[0].houses[1].bankrupt_years += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "bankrupt_house_year_ratio"));
    }
    SUBCASE("honor share inclusive boundary") {
        f.worlds[0].houses[0].honor_end = 300;
        CHECK(render_ai_only(f.options, f.worlds).violations.empty());
        f.worlds[0].houses[0].honor_end += 1;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "strongest_honor_share"));
    }
    SUBCASE("honor denominator retains negative honor") {
        f.worlds[0].houses[0].honor_end = 300;
        f.worlds[0].houses[1].honor_end = -100;
        f.worlds[0].houses[2].honor_end = -100;
        const auto root = f.json();
        CHECK(metric(root, "strongest_honor_share").find("numerator")->as_i64() == 300);
        CHECK(metric(root, "strongest_honor_share").find("denominator")->as_i64() == 200);
    }
}

TEST_CASE("ai statistics: zero observations and unsupported statistical samples are explicit") {
    StatisticsFixture f;
    SUBCASE("empty worlds") {
        f.worlds.clear();
        const auto root = f.json();
        CHECK(root.find("worlds")->items.empty());
        CHECK(metric(root, "race_rejected_ratio").find("status")->text == "unsupported_sample");
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "invalid statistical sample"));
    }
    SUBCASE("no commands or passes") {
        for (auto& world : f.worlds) {
            world.commands = 0;
            world.passes = 0;
            world.partial = 0;
            world.race_rejected = 0;
        }
        const auto root = f.json();
        CHECK(metric(root, "race_rejected_ratio").find("denominator")->as_i64() == 0);
        CHECK(metric(root, "partial_pass_ratio").find("status")->text == "unsupported_sample");
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "missing command/pass"));
    }
    SUBCASE("short sample preserves strict limits") {
        f.options.years = 1;
        f.options.seeds = 1;
        f.worlds.resize(1);
        f.worlds[0].emit_rejected = 1;
        f.worlds[0].player_inbox_peak = 3;
        const auto report = render_ai_only(f.options, f.worlds);
        CHECK(violation_contains(report, "invalid statistical sample"));
        CHECK(violation_contains(report, "emit_rejected"));
        CHECK(violation_contains(report, "player_inbox_peak"));
        CHECK_FALSE(violation_contains(report, "family_per_house_year outside"));
    }
    SUBCASE("three-house sample does not invent an honor-share limit") {
        for (auto& world : f.worlds)
            world.houses.pop_back();
        CHECK(metric(f.json(), "strongest_honor_share").find("status")->text == "unsupported_sample");
        CHECK(render_ai_only(f.options, f.worlds).violations.empty());
    }
    SUBCASE("unmeasured metrics stay unavailable") {
        const auto root = f.json();
        CHECK(metric(root, "own_tax_policy_riots").find("status")->text == "unavailable");
        CHECK(metric(root, "archetype_action_distinction").find("status")->text == "unavailable");
        CHECK(metric(root, "difficulty_ap_monotonicity").find("status")->text == "unavailable");
    }
    SUBCASE("repeated seed does not count as an independent world sample") {
        f.worlds[1].seed = f.worlds[0].seed;
        CHECK(violation_contains(render_ai_only(f.options, f.worlds), "invalid statistical sample"));
    }
}

TEST_CASE("ai statistics: rational comparisons cannot overflow uint64 cross products") {
    StatisticsFixture f;
    f.worlds.resize(1);
    f.options.seeds = 1;
    f.worlds[0].passes = std::numeric_limits<std::uint64_t>::max();
    f.worlds[0].partial = f.worlds[0].passes / 10;
    CHECK(metric(f.json(), "partial_pass_ratio").find("status")->text == "pass");
    f.worlds[0].partial += 1;
    CHECK(metric(f.json(), "partial_pass_ratio").find("status")->text == "fail");
}

}  // namespace
