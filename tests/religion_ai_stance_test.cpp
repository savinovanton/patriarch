#include "pat/sim/ai/reasons.hpp"
#include "pat/sim/religion/ai_stance.hpp"
#include "pat/sim/religion/commands.hpp"

#include <doctest/doctest.h>

#include <algorithm>

#include "religion_ai_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::religion_ai;
using pat::core::Fixed32;
}  // namespace

TEST_CASE("religion ai stance: documented -41 and +58 use one additive evaluation") {
    Scene scene;
    const auto content = scene.content();
    for (std::size_t i = 0; i < 2; ++i) {
        const ai::AiView view(scene.world, scene.houses[i], scene.policies, nullptr, nullptr, &content);
        const auto stance = view.faith_stance();
        REQUIRE(stance);
        CHECK(stance->evaluation.utility == (i == 0 ? -41 : 58));
        CHECK(stance->evaluation.breakdown.is_consistent());
        CHECK(stance->evaluation.threshold == 20);
        CHECK(stance->order.has_value() == (i == 1));
    }
}

TEST_CASE("religion ai stance: grievance uses court favor independently of church favor") {
    Scene scene;
    const auto content = scene.content();
    const ai::AiView view(scene.world, scene.houses[1], scene.policies, nullptr, nullptr, &content);
    const auto original = view.faith_stance();
    REQUIRE(original);
    CHECK(original->evaluation.utility == 58);

    auto church = scene.world.dynasty_faith(scene.houses[1]);
    church.favor_x100 = 7000;
    REQUIRE(scene.world.set_dynasty_faith(church));
    const auto church_changed = view.faith_stance();
    REQUIRE(church_changed);
    CHECK(church_changed->evaluation.utility == original->evaluation.utility);

    court::Favor court;
    court.dynasty = scene.houses[1];
    court.favor_x100 = 4000;
    REQUIRE(scene.world.set_court_favor(court));
    const auto court_changed = view.faith_stance();
    REQUIRE(court_changed);
    CHECK(court_changed->evaluation.utility == 52);
    CHECK(scene.world.dynasty_faith(scene.houses[1]).favor_x100 == 7000);
}

TEST_CASE("religion ai stance: inclusive thresholds hysteresis locks and cooldown") {
    const auto rules = rel::ReligionRules::defaults();
    rel::DynastyFaithRow row;
    rel::StanceInputs inputs;
    inputs.emperor_authority_x100 = 0;
    const auto evaluate = [&](int utility, int bias = 1000) {
        inputs.zeal = utility + rules.ai_cost;
        return rel::evaluate_stance(rules, row, kStart, inputs, bias);
    };
    CHECK_FALSE(evaluate(19).target);
    CHECK(evaluate(20).target == rel::FaithStance::Schism);
    CHECK_FALSE(evaluate(29, 1500).target);
    CHECK(evaluate(30, 1500).target == rel::FaithStance::Schism);
    row.stance = rel::FaithStance::Schism;
    CHECK_FALSE(evaluate(-19).target);
    CHECK(evaluate(-20, 1500).target == rel::FaithStance::Support);
    row.cooldown_until = kStart + 1;
    CHECK(evaluate(-50).reason == 403);
    row.cooldown_until = kStart;
    CHECK(evaluate(-50).target == rel::FaithStance::Support);
    row.locked_until = kStart + 1;
    CHECK(evaluate(-50).reason == 403);
    row.pending_target = 1;
    CHECK(evaluate(-50).reason == 408);
    CHECK_FALSE(evaluate(-50).target);
}

TEST_CASE("religion ai stance: six month slots never repeat on days 29 to 31") {
    const auto rules = rel::ReligionRules::defaults();
    for (std::uint32_t id = 0; id < 35; ++id) {
        int decisions = 0;
        for (auto date = kStart; date < date_plus_months(kStart, 12); date = date + 1) {
            if (!rel::stance_decision_slot(DynastyId(id), date, rules))
                continue;
            CHECK(date.day() == static_cast<int>(id % 28U + 1));
            CHECK(static_cast<std::uint32_t>(date.month()) % 6U == id % 6U);
            ++decisions;
        }
        CHECK(decisions == 2);
    }
}

TEST_CASE("religion ai stance: autonomous slot skips players and managed houses") {
    Scene scene;
    CHECK(scene.autonomous().empty());  // house 1 has day 2, not day 1.
    scene.advance_to(kStart + 1);
    auto emitted = scene.autonomous();
    REQUIRE(emitted.size() == 1);
    CHECK(std::holds_alternative<cmd::SetFaithStance>(emitted.front().payload));
    CHECK(validate(scene.world, emitted.front(), scene.content(), CommandSource::Internal));
    scene.manage(1);
    CHECK(scene.autonomous().empty());
    Scene player;
    pat::test::start_game(player.world, player.houses[1]);
    player.advance_to(kStart + 1);
    CHECK(player.autonomous().empty());
}

TEST_CASE("religion ai stance: successful starts journal exactly three ordered preprice terms") {
    Scene scene;
    const auto content = scene.content();
    const Command order{scene.houses[1], cmd::SetFaithStance{scene.houses[1], 2}};
    REQUIRE(validate(scene.world, order, content));
    apply(scene.world, order, content);
    std::vector<rel::LogEntry> reasons;
    for (const auto& entry : scene.world.religion().log)
        if (entry.kind == rel::LogKind::AiStance)
            reasons.push_back(entry);
    REQUIRE(reasons.size() == 3);
    CHECK(reasons[0].a == 21701);
    CHECK(reasons[0].b == 80);
    CHECK(reasons[1].a == 21705);
    CHECK(reasons[1].b == -40);
    CHECK(reasons[2].a == 21704);
    CHECK(reasons[2].b == -21);
    CHECK_FALSE(validate(scene.world, order, content));
    const Command cancel{scene.houses[1], cmd::SetFaithStance{scene.houses[1], 1}};
    REQUIRE(validate(scene.world, cancel, content));
    apply(scene.world, cancel, content);
    CHECK(std::ranges::count(scene.world.religion().log, rel::LogKind::AiStance, &rel::LogEntry::kind) == 3);
    CHECK_FALSE(scene.world.append_religion_log(
        {0, kNoDate, rel::LogKind::AiStance, scene.houses[1].value(), 21706, 0}));
    pat::test::require_valid(scene.world);
}

TEST_CASE("religion ai stance: zero and equal terms retain ascending code order") {
    auto rules = rel::ReligionRules::defaults();
    rules.ai_cost = rules.ai_pressure_emperor_pm = 0;
    rel::StanceInputs inputs;
    const auto evaluation = rel::evaluate_stance(rules, {}, kStart, inputs);
    const auto terms = ai::strongest_terms(evaluation.breakdown, true, true);
    REQUIRE(terms.size() == 3);
    for (std::size_t i = 0; i < terms.size(); ++i)
        CHECK(evaluation.breakdown.node(terms[i]).code == 21701 + i);
    inputs.zeal = 20;
    inputs.estates_pm = 400;
    const auto tied = rel::evaluate_stance(rules, {}, kStart, inputs);
    const auto top = ai::strongest_terms(tied.breakdown, true, true);
    CHECK(tied.breakdown.node(top[0]).code == 21701);
    CHECK(tied.breakdown.node(top[1]).code == 21703);
    CHECK(tied.breakdown.node(top[2]).code == 21702);
}

TEST_CASE("religion ai stance: completion enforces five calendar years and player starts stay private") {
    Scene scene;
    const auto content = scene.content();
    const Command start{scene.houses[1], cmd::SetFaithStance{scene.houses[1], 2}};
    REQUIRE(validate(scene.world, start, content));
    apply(scene.world, start, content);
    const auto due = scene.world.dynasty_faith(scene.houses[1]).pending_due;
    scene.advance_to(due);
    const Command finish{{},
                         cmd::ApplyFaithStance{scene.houses[1], 2, 2, cmd::ApplyFaithStance::kTransition}};
    REQUIRE(validate(scene.world, finish, content, CommandSource::Internal));
    apply(scene.world, finish, content);
    const auto ready = date_plus_months(due, 60);
    CHECK(scene.world.dynasty_faith(scene.houses[1]).cooldown_until == ready);
    const Command back{scene.houses[1], cmd::SetFaithStance{scene.houses[1], 1}};
    scene.advance_to(ready - 1);
    CHECK_FALSE(validate(scene.world, back, content));
    scene.advance_to(ready);
    CHECK(validate(scene.world, back, content));
    Scene player;
    pat::test::start_game(player.world, player.houses[1]);
    const auto player_content = player.content();
    REQUIRE(validate(player.world, start, player_content));
    apply(player.world, start, player_content);
    CHECK(std::ranges::count(player.world.religion().log, rel::LogKind::AiStance, &rel::LogEntry::kind) == 0);
}
