#include "pat/data/content_source.hpp"
#include "pat/game/campaign_views.hpp"
#include "pat/game/tooltip_view.hpp"
#include "pat/game/world_view.hpp"
#include "pat/loc/localizer.hpp"
#include "pat/sim/game/goal_commands.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

#include "game_goal_fixture.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
using namespace pat::sim::game;
using test::campaign::kPlayer;
using test::campaign::kRival;

const loc::Localizer& strings() {
    static const data::DirectorySource source{std::filesystem::path(PATRIARCH_DATA_DIR)};
    static const auto loaded = loc::load_localization(source);
    REQUIRE(loaded.ok());
    return loaded.localizer;
}

}  // namespace

TEST_CASE("Campaign goal cards show live progress and the command validator controls available choices") {
    const auto& loc = strings();
    const GameRules rules;
    auto world = test::campaign::goal_world(Goal::Survive);
    REQUIRE(world.set_goal({.slot = kSecondarySlot, .goal = Goal::Office, .chosen = world.today()}));

    auto view = pat::game::build_goal_view(loc, world, rules);
    REQUIRE(view.primary.has_value());
    REQUIRE(view.secondary.has_value());
    CHECK(view.primary->id == "survive");
    CHECK(view.secondary->id == "office");
    CHECK(view.primary->deadline == pat::game::format_date(loc, rules.goals.survive_deadline));
    CHECK(view.change_terms.find(pat::game::format_factor(loc, rules.change_factor_pm)) != std::string::npos);
    CHECK(view.primary->breakdown.terms.size() == 4);
    const auto locked = std::ranges::find(view.primary_choices, "throne", &ui::GoalChoiceView::id);
    REQUIRE(locked != view.primary_choices.end());
    CHECK_FALSE(locked->enabled);
    CHECK(locked->denial.find(pat::game::format_date(
              loc, date_plus_months(world.today(), rules.goals.change_lock_months))) != std::string::npos);
    const auto sandbox = std::ranges::find(view.secondary_choices, "sandbox", &ui::GoalChoiceView::id);
    REQUIRE(sandbox != view.secondary_choices.end());
    CHECK_FALSE(sandbox->enabled);
    CHECK(sandbox->denial == loc.format("ui.campaign.goal.sandbox_secondary"));

    (void)world.advance_day();
    const auto before = world.compute_hash();
    view = pat::game::build_goal_view(loc, world, rules);
    REQUIRE(view.primary.has_value());
    CHECK(view.primary->progress_ppm == kMaxGoalProgressPpm);
    CHECK(view.primary->status == ui::GoalStatus::Active);
    CHECK(view.primary->resolved.empty());
    CHECK(world.compute_hash() == before);
}

TEST_CASE("Campaign goal orders recheck the selected slot and distinguish a first choice from a change") {
    GameRules rules;
    const auto world = test::campaign::goal_world(Goal::Survive);
    const auto order = [&](std::uint8_t slot, std::string_view id) {
        return pat::game::campaign_goal_order(world, rules, slot, id);
    };
    CHECK_FALSE(order(2, "office"));
    CHECK_FALSE(order(kSecondarySlot, ""));
    CHECK_FALSE(order(kSecondarySlot, "unknown"));
    CHECK_FALSE(order(kSecondarySlot, "sandbox"));
    CHECK_FALSE(order(kPrimarySlot, "throne"));  // opening lock
    const auto first = order(kSecondarySlot, "office");
    REQUIRE(first.has_value());
    CHECK(first->actor == kPlayer);
    REQUIRE(std::holds_alternative<cmd::SetGoal>(first->payload));
    CHECK(std::get<cmd::SetGoal>(first->payload).slot == kSecondarySlot);
    CHECK(std::get<cmd::SetGoal>(first->payload).goal == Goal::Office);
    rules.goals.change_lock_months = 0;
    const auto replacement = order(kPrimarySlot, "throne");
    REQUIRE(replacement.has_value());
    CHECK(replacement->actor == kPlayer);
    REQUIRE(std::holds_alternative<cmd::ChangeGoal>(replacement->payload));
    CHECK(std::get<cmd::ChangeGoal>(replacement->payload).slot == kPrimarySlot);
    CHECK(std::get<cmd::ChangeGoal>(replacement->payload).goal == Goal::Throne);
    rules.offered_goals[static_cast<std::size_t>(Goal::Throne)] = false;
    CHECK_FALSE(order(kPrimarySlot, "throne"));
}

TEST_CASE("Campaign final view: THR-A5 and DYN-A6 show the live verdict on the day it was issued") {
    const auto& loc = strings();
    const GameRules rules;
    const auto succession = SuccessionRules::defaults();
    const std::array scored{kRival, kPlayer};
    for (const bool extinction : {false, true}) {
        CAPTURE(extinction);
        auto run = test::campaign::campaign_simulation(test::campaign::goal_world(Goal::Survive), rules);
        const auto& world = run.world();
        if (extinction) {
            const auto head = world.dynasties().head[kPlayer.index()];
            REQUIRE(run.submit({{}, cmd::Die{head, CauseOfDeath::Illness}}));
        }
        (void)run.tick();
        REQUIRE(world.game().setup.end_date == test::campaign::kDeadline);
        const auto before = world.compute_hash();
        const auto view = pat::game::build_final_screen_view(loc, world, rules, scored, succession);
        CHECK(view.outcome == (extinction ? ui::FinalOutcome::Defeat : ui::FinalOutcome::Victory));
        CHECK(view.can_continue == !extinction);
        CHECK_FALSE(view.title.empty());
        CHECK_FALSE(view.reason.empty());
        CHECK(view.end_date == pat::game::format_date(loc, world.today()));
        REQUIRE(view.goals.size() == 1);
        CHECK(view.goals.front().id == "survive");
        if (extinction) {
            CHECK(world.game().setup.end_reason == EndReason::Extinction);
            const auto result =
                validate(world, {kPlayer, cmd::SetGoal{kSecondarySlot, Goal::Office}}, run.installed_rules());
            REQUIRE_FALSE(result.has_value());
            CHECK(result.error().code == static_cast<std::uint16_t>(GameDenial::GameOver));
        } else {
            CHECK(world.game().setup.end_reason == EndReason::GoalReached);
            CHECK(view.goals.front().status == ui::GoalStatus::Done);
            CHECK(view.goals.front().progress_ppm == kMaxGoalProgressPpm);
        }
        CHECK(world.compute_hash() == before);
    }
}

TEST_CASE("Campaign final view projects the ending, score history, chronicle and decision consequences") {
    const auto& loc = strings();
    const auto start = Date::from_ymd(1703, 1, 1);
    auto world = test::campaign::goal_world(Goal::Survive, start);
    const GameRules rules;
    const auto succession = SuccessionRules::defaults();
    const std::array scored{kRival, kPlayer};
    CHECK(pat::game::build_final_screen_view(loc, world, rules, scored, succession).outcome ==
          ui::FinalOutcome::None);
    REQUIRE(world.set_score_snapshot({1703, kPlayer, 200}));
    REQUIRE(world.set_score_snapshot({1703, kRival, 170}));

    KeyDecision decision;
    decision.tag = static_cast<std::uint16_t>(CommandType::TakeLoan);
    decision.date = world.today();
    decision.after_due = decision.date + 1;
    decision.before = {.score = 120, .treasury_rub = 100, .favor_x100 = 2500};
    const auto completed = world.append_key_decision(decision);
    REQUIRE(completed.outcome == DecisionOutcome::Stored);
    (void)world.advance_day();
    REQUIRE(
        world.complete_key_decision(completed.seq, {.score = 200, .treasury_rub = 90, .favor_x100 = 2750}));
    decision.date = world.today();
    decision.after_due = decision.date + 2;
    REQUIRE(world.append_key_decision(decision).outcome == DecisionOutcome::Stored);

    const auto head = world.dynasties().head[kPlayer.index()];
    REQUIRE(world.record_chronicle_note(kPlayer, head, {}, kNoteComeOfAge));
    REQUIRE(world.record_chronicle_note(kPlayer, head, {}, kNoteComeOfAge));
    REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));
    pat::game::CampaignViewNames names;
    names.house = [&](DynastyId house) { return house == kPlayer ? "Голицыны" : "Шереметевы"; };
    const auto before = world.compute_hash();
    const auto view = pat::game::build_final_screen_view(loc, world, rules, scored, succession, names);
    CHECK(view.outcome == ui::FinalOutcome::TimeLimit);
    CHECK(view.house == "Голицыны");
    CHECK(view.can_continue);
    CHECK(view.end_date == pat::game::format_date(loc, world.today()));
    CHECK_FALSE(view.score.terms.empty());
    REQUIRE(view.graph.size() == 2);
    CHECK(view.graph.front().house == view.house);
    CHECK(view.graph.front().player);
    REQUIRE(view.graph.front().points.size() == 1);
    CHECK(view.graph.front().points.front().score == 200);
    CHECK_FALSE(view.heads.empty());
    CHECK(std::ranges::count_if(view.chronicle, [&](const auto& row) { return row.text == view.reason; }) ==
          1);
    CHECK(std::ranges::count_if(view.chronicle, [](const auto& row) {
              return row.text.find("совершеннолет") != std::string::npos;
          }) == 1);
    REQUIRE(view.decisions.size() == 2);
    CHECK(view.decisions[0].title == loc.format("ui.campaign.decision.loan"));
    REQUIRE(view.decisions[0].metrics.size() == 7);
    CHECK(view.decisions[0].metrics.front().delta == pat::game::format_decimal(loc, 80, 0, true));
    CHECK(view.decisions[0].metrics.back().delta == pat::game::format_decimal(loc, 250, 2, true));
    REQUIRE_FALSE(view.decisions[1].metrics.empty());
    CHECK(view.decisions[1].metrics.front().after.empty());
    CHECK(view.decisions[1].metrics.front().delta.empty());
    CHECK(world.compute_hash() == before);
}

TEST_CASE("Campaign sandbox deadline includes the years played after victory and retains the original win") {
    const auto& loc = strings();
    const GameRules rules;
    const auto deadline = rules.goals.end_date;
    const auto victory = deadline - 1;
    auto world = test::campaign::goal_world(Goal::Survive, victory);
    REQUIRE(world.end_game(GameStatus::Won, EndReason::GoalReached, victory));
    GoalRow sandbox;
    sandbox.slot = kPrimarySlot;
    sandbox.goal = Goal::Sandbox;
    sandbox.chosen = victory;
    REQUIRE(world.set_goal(sandbox));
    REQUIRE(world.enter_sandbox());
    (void)world.advance_day();
    REQUIRE(world.set_score_snapshot({static_cast<std::int16_t>(deadline.year()), kPlayer, 410}));
    REQUIRE(world.set_game_summary_shown(true));
    const std::array scored{kRival, kPlayer};
    const auto report =
        pat::game::build_final_screen_view(loc, world, rules, scored, SuccessionRules::defaults());
    CHECK(report.outcome == ui::FinalOutcome::Sandbox);
    CHECK(report.end_date == pat::game::format_date(loc, deadline));
    CHECK(report.reason == loc.format("ui.campaign.final.reason.time"));
    REQUIRE_FALSE(report.graph.empty());
    REQUIRE_FALSE(report.graph.front().points.empty());
    CHECK(report.graph.front().points.back().score == 410);
    REQUIRE(report.chronicle.size() >= 2);
    CHECK(report.chronicle.back().text == report.reason);
    CHECK(std::ranges::any_of(report.chronicle, [&](const auto& entry) {
        return entry.date == pat::game::format_date(loc, victory) &&
               entry.text == loc.format("ui.campaign.final.reason.goal");
    }));
    CHECK(world.game().setup.won_date == victory);
    CHECK(world.game().setup.end_date == victory);
}

TEST_CASE("Campaign sandbox summary appears at the deadline without a recorded campaign end date") {
    const auto& loc = strings();
    const GameRules rules;
    const auto succession = SuccessionRules::defaults();
    const auto deadline = rules.goals.end_date;
    auto world = test::campaign::goal_world(Goal::Sandbox, deadline);
    REQUIRE(world.enter_sandbox());
    const std::array scored{kRival, kPlayer};
    CHECK(pat::game::build_final_screen_view(loc, world, rules, scored, succession).outcome ==
          ui::FinalOutcome::None);
    REQUIRE(world.set_game_summary_shown(true));
    REQUIRE(world.game().setup.end_date == kNoDate);
    const auto view = pat::game::build_final_screen_view(loc, world, rules, scored, succession);
    CHECK(view.outcome == ui::FinalOutcome::Sandbox);
    CHECK(view.end_date == pat::game::format_date(loc, deadline));
    CHECK(view.can_continue);
    REQUIRE_FALSE(view.chronicle.empty());
    CHECK(view.chronicle.back().text == view.reason);
}
