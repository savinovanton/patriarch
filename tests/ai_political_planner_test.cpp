#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/political_planner.hpp"
#include "pat/sim/ai/utility.hpp"
#include "pat/sim/crisis/claims.hpp"
#include "pat/sim/crisis/plot_math.hpp"
#include "pat/sim/crisis/throne.hpp"
#include "pat/sim/economy/money.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "crisis_plot_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::sim;
using namespace pat::sim::crisis;
using namespace pat::test::crisis_plot;
namespace runtime = pat::sim::ai::runtime;

struct Scene : Fixture {
    ai::AiRules policies = ai::AiRules::defaults();

    Scene() {
        for (auto& level : policies.difficulty)
            level.noise_pm = 0;
    }

    void manage(DynastyId house, Stance stance, HouseAiMode mode = HouseAiMode::Agent) {
        if (!world.ai_enabled())
            REQUIRE(world.enable_ai(ai::Difficulty::Realistic, ai::kAllowPlayerAutopilot));
        ai::Agent agent;
        agent.dynasty = house;
        agent.mode = mode;
        agent.base_tier = agent.tier = 1;
        agent.due = world.today();
        agent.archetype = stance == Stance::Loyalist ? ai::Archetype::Loyalist : ai::Archetype::Schemer;
        REQUIRE(world.set_ai_agent(agent));
        const auto loyalty = stance == Stance::Loyalist ? 4000 : stance == Stance::Plotter ? -4500 : 0;
        REQUIRE(world.set_crisis_stance({house, stance, loyalty, world.today()}));
    }

    void unrest() {
        auto realm = world.crisis().realm;
        realm.phase = realm.max_phase = 1;
        realm.phase_since = world.today();
        REQUIRE(world.set_crisis_realm(realm));
    }

    void vacancy(int days = 10) {
        auto realm = world.crisis().realm;
        realm.emperor = {};
        realm.interregnum_since = world.today();
        realm.interregnum_until = world.today() + days;
        realm.interregnum_reason = InterregnumReason::NoHeir;
        realm.phase = realm.max_phase = kCoupWindowPhase;
        REQUIRE(world.set_crisis_realm(realm));
    }

    void unregistered_plotter(int strength = 35) {
        manage(kOrganizer, Stance::Plotter);
        unrest();
        REQUIRE(world.remove_crisis_claim(candidate));
        rules->claims.blood.fill(0);
        rules->claims.legal.fill(0);
        rules->claims.penalty_outside_line = 0;
        rules->claims.support_houses_max = 0;
        rules->claims.support_council_max = 0;
        rules->claims.support_guard_cap = 0;
        rules->claims.support_prestige_div = 1;
        rules->claims.support_prestige_cap = strength;
    }
};

std::optional<Command> choose(Scene& scene, DynastyId actor, ai::GoalKind goal) {
    const auto content = scene.content();
    const ai::AiView view(scene.world, actor, scene.policies, nullptr, nullptr, &content);
    WorkBudget budget;
    budget.reset(100000);
    runtime::DecisionLogWriter log;
    runtime::TickReservations reservations;
    std::vector<Command> emitted;
    runtime::CommandSink sink(scene.world, actor, content, reservations, emitted, log);
    runtime::PassContext context{view, scene.policies, budget, sink, log};
    context.goal_ap = ai::kMaxAp;
    for (auto& rating : context.ratings)
        rating = {10000, 10000};
    runtime::PoliticalPlanner planner;
    CHECK(planner.id() == ai::PlannerId::Political);
    auto facts = view.goal_facts();
    planner.opportunities(view, scene.policies, facts);
    runtime::PlanFrame frame;
    frame.started = scene.world.today();
    frame.planner = planner.id();
    frame.goals[0] = static_cast<std::uint8_t>(goal);
    const auto hash = scene.world.compute_hash();
    CHECK(planner.step(context, goal, frame) != runtime::StepResult::NeedMoreBudget);
    CHECK(scene.world.compute_hash() == hash);
    if (!frame.best_key)
        return std::nullopt;
    const auto tag = static_cast<CommandType>(frame.best_tag);
    const auto plan = planner.materialize(view, goal, frame.best_key, tag);
    REQUIRE(plan.has_value());
    const auto* quote = context.quoted(frame.best_key, tag);
    REQUIRE(quote != nullptr);
    CHECK(quote->payload == plan->payload);
    CHECK(scene.world.compute_hash() == hash);
    Command command{actor, plan->payload};
    CHECK(validate(scene.world, command, content, CommandSource::Internal).has_value());
    CHECK(type_of(command) != CommandType::ExecuteCoup);
    if (const auto* join = std::get_if<cmd::JoinPlot>(&command.payload)) {
        CHECK(join->house == actor);
        CHECK(join->flags == 0);
    }
    return command;
}

void expose(Scene& scene, PlotId id, std::int32_t exposure = 3000) {
    const auto& plot = *scene.world.find_crisis_plot(id);
    const Command order{
        {},
        cmd::AdvancePlot{
            id, cmd::AdvancePlot::kWeekly, plot.readiness_x100, plot.secrecy_x100, exposure, plot.known}};
    const auto stats =
        process_commands(scene.world, {&order, 1}, CommandSource::Internal, scene.log, scene.content());
    REQUIRE(stats.rejected == 0);
}
}  // namespace

TEST_CASE("political planner: a permitted public rumour can denounce the player's house") {
    Scene scene;
    const auto plot = scene.start();
    pat::test::start_game(scene.world, kOrganizer);
    scene.manage(kAlly, Stance::Loyalist);
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::GainFavor).has_value());
    expose(scene, plot);
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::GainFavor).has_value());
    const auto due =
        date_plus_months(scene.world.today(), scene.rules->balance.stance_loyalist_denounce_delay_months);
    while (scene.world.today() < due - 1)
        (void)scene.world.advance_day();
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::GainFavor).has_value());
    (void)scene.world.advance_day();
    const auto order = choose(scene, kAlly, ai::GoalKind::GainFavor);
    REQUIRE(order.has_value());
    const auto* report = std::get_if<cmd::Denounce>(&order->payload);
    REQUIRE(report != nullptr);
    CHECK(report->plot == plot);
    CHECK(report->accused == kOrganizer);
    // The visibility boundary still applies after the rumour's delay elapsed.
    auto hidden = *scene.world.find_crisis_plot(plot);
    hidden.exposure_x100 = 0;
    REQUIRE(scene.world.update_crisis_plot(hidden));
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::GainFavor).has_value());
}

TEST_CASE("political planner: registered plot candidates retain E12 phase and strength gates") {
    Scene scene;
    scene.manage(kOrganizer, Stance::Plotter);
    CHECK_FALSE(choose(scene, kOrganizer, ai::GoalKind::PreparePlot).has_value());
    scene.unrest();
    const auto order = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    CHECK(*order == scene.start_order());
    const auto score =
        claim_strength(scene.world, scene.candidate, scene.head(kCrown), scene.content()).strength_x100;
    REQUIRE(score < kMaxPointsX100);
    scene.rules->balance.stance_ai_candidate_min = score / 100 + 1;
    CHECK_FALSE(choose(scene, kOrganizer, ai::GoalKind::PreparePlot).has_value());
    scene.rules->balance.stance_ai_candidate_min = 0;
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    // Removing the useful claim must not force a zero-score own fallback into an issued order.
    CHECK_FALSE(choose(scene, kOrganizer, ai::GoalKind::PreparePlot).has_value());
    CHECK(scene.world.crisis().claims.empty());
}

TEST_CASE("political planner: an unregistered own candidate reaches a real plot decision without a claim") {
    Scene scene;
    scene.unregistered_plotter();
    const auto candidate = scene.head(kOrganizer);
    const auto content = scene.content();
    const auto strength = claim_strength(
        scene.world, candidate, throne_predecessor(scene.world), content, nullptr, nullptr, kOrganizer);
    REQUIRE(strength.strength_x100 == 3500);
    CHECK_FALSE(strength.blood);
    CHECK_FALSE(strength.marriage);
    CHECK_FALSE(strength.force);
    CHECK_FALSE(
        validate_claim(scene.world, kOrganizer, cmd::PressClaim{candidate, ClaimBasis::Blood}, content));
    REQUIRE(scene.world.crisis().claims.empty());
    const ai::AiView view(scene.world, kOrganizer, scene.policies, nullptr, nullptr, &content);
    WorkBudget budget;
    budget.reset(100000);
    runtime::DecisionLogWriter log;
    runtime::TickReservations reservations;
    std::vector<Command> emitted;
    runtime::CommandSink sink(scene.world, kOrganizer, content, reservations, emitted, log);
    runtime::PassContext context{view, scene.policies, budget, sink, log};
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::PoliticalPlanner>()));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::Knowledge knowledge;
    runtime::PlanFrame frame;
    frame.dynasty = kOrganizer;
    frame.started = scene.world.today();
    const auto hash = scene.world.compute_hash();
    agent.perceive(context, knowledge);
    REQUIRE(knowledge.facts.best_claim == 35);
    CHECK_FALSE(knowledge.facts.own_claim);
    const auto factors = ai::factors(ai::GoalKind::PreparePlot, scene.policies.goals, knowledge.facts);
    CHECK(factors.need > 0);
    CHECK(factors.opportunity > 0);
    REQUIRE(agent.survey(context, knowledge, frame) == runtime::StepResult::Done);
    runtime::GoalSet goals;
    agent.deliberate(context, knowledge, goals);
    REQUIRE_FALSE(goals.empty());
    CHECK(goals.front().goal == ai::GoalKind::PreparePlot);
    REQUIRE(agent.act(context, goals, frame) == runtime::StepResult::Done);
    REQUIRE(emitted.size() == 1);
    CHECK(emitted.front() ==
          Command{kOrganizer,
                  cmd::StartPlot{
                      PlotKind::ChangeSovereign, candidate, scene.head(kCrown), scene.head(kOrganizer)}});
    CHECK(validate(scene.world, emitted.front(), content, CommandSource::Internal));
    CHECK(context.commitment.goal == static_cast<std::uint8_t>(ai::GoalKind::PreparePlot));
    CHECK(context.commitment.object == ai::object_key(ai::ObjKind::Person, candidate.value()));
    CHECK(view.commitment_active(context.commitment.object));
    CHECK(scene.world.compute_hash() == hash);
    REQUIRE(scene.execute({emitted.front()}).applied == 1);
    REQUIRE(scene.world.crisis().plots.size() == 1);
    CHECK(scene.world.crisis().plots.front().candidate == candidate);
    CHECK(scene.world.crisis().claims.empty());
}

TEST_CASE("political planner: own plot fallback keeps strength age ownership stance and mode boundaries") {
    Scene scene;
    scene.unregistered_plotter();
    auto expected = scene.head(kOrganizer);
    bool permitted = true;
    SUBCASE("35 is sufficient and equal own candidates prefer the smaller id") {
        const auto equal = scene.person(kOrganizer);
        REQUIRE(expected < equal);
    }
    SUBCASE("a stronger own adult wins") {
        scene.rules->claims.blood[0] = 1;
        expected = scene.person(kOrganizer, kAdultBirth, scene.head(kCrown));
    }
    SUBCASE("34 is insufficient") {
        scene.rules->claims.support_prestige_cap = 34;
        permitted = false;
    }
    SUBCASE("a stronger minor cannot rescue weak adults") {
        scene.rules->claims.support_prestige_cap = 34;
        scene.rules->claims.blood[0] = 100;
        (void)scene.person(kOrganizer, Date::from_ymd(1687, 5, 21), scene.head(kCrown));
        permitted = false;
    }
    SUBCASE("an unregistered foreign adult is not the fallback") {
        scene.rules->claims.support_prestige_cap = 34;
        scene.rules->claims.blood[0] = 100;
        (void)scene.person(kAlly, kAdultBirth, scene.head(kCrown));
        permitted = false;
    }
    SUBCASE("phase zero remains disabled") {
        auto realm = scene.world.crisis().realm;
        realm.phase = realm.max_phase = 0;
        REQUIRE(scene.world.set_crisis_realm(realm));
        permitted = false;
    }
    SUBCASE("loyalists keep their prior behavior") {
        scene.manage(kOrganizer, Stance::Loyalist);
        permitted = false;
    }
    SUBCASE("opportunists gain no claim-free plot") {
        scene.manage(kOrganizer, Stance::Opportunist);
        permitted = false;
    }
    SUBCASE("background houses gain no new fallback") {
        scene.manage(kOrganizer, Stance::Plotter, HouseAiMode::Background);
        permitted = false;
    }
    SUBCASE("the human player's autopilot remains disabled") {
        pat::test::start_game(scene.world, kOrganizer);
        scene.manage(kOrganizer, Stance::Plotter, HouseAiMode::Autopilot);
        permitted = false;
    }
    const auto content = scene.content();
    const ai::AiView view(scene.world, kOrganizer, scene.policies, nullptr, nullptr, &content);
    auto facts = view.goal_facts();
    runtime::PoliticalPlanner planner;
    planner.opportunities(view, scene.policies, facts);
    CHECK((facts.best_claim >= scene.policies.goals.claim_strength_min) == permitted);
    const auto order = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    CHECK(order.has_value() == permitted);
    if (permitted) {
        REQUIRE(order.has_value());
        CHECK(*order ==
              Command{kOrganizer,
                      cmd::StartPlot{
                          PlotKind::ChangeSovereign, expected, scene.head(kCrown), scene.head(kOrganizer)}});
    }
    CHECK(scene.world.crisis().claims.empty());
    CHECK(scene.world.crisis().plots.empty());
}

TEST_CASE("political planner: joining requires visibility and invitation score without sending invitations") {
    Scene scene;
    const auto plot = scene.start();
    scene.manage(kAlly, Stance::Plotter);
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::PreparePlot).has_value());
    scene.unrest();
    const Command independent_plot{
        kAlly,
        cmd::StartPlot{PlotKind::ChangeSovereign, scene.candidate, scene.head(kCrown), scene.head(kAlly)}};
    const auto hidden_order = choose(scene, kAlly, ai::GoalKind::PreparePlot);
    REQUIRE(hidden_order.has_value());
    CHECK(*hidden_order == independent_plot);
    auto visible = *scene.world.find_crisis_plot(plot);
    visible.exposure_x100 = 3000;
    REQUIRE(scene.world.update_crisis_plot(visible));
    const auto order = choose(scene, kAlly, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    const auto* join = std::get_if<cmd::JoinPlot>(&order->payload);
    REQUIRE(join != nullptr);
    CHECK(join->plot == plot);
    CHECK(join->house == kAlly);
    CHECK(join->character == scene.head(kAlly));
    CHECK(join->flags == 0);
    const auto invitation_score =
        invite_score_x100(scene.world, visible, kAlly, *scene.rules, *scene.court_rules);
    REQUIRE(invitation_score < kMaxPointsX100);
    scene.rules->balance.plot_accept_threshold = invitation_score / 100 + 1;
    const auto refused_order = choose(scene, kAlly, ai::GoalKind::PreparePlot);
    REQUIRE(refused_order.has_value());
    CHECK(*refused_order == independent_plot);
}

TEST_CASE("political planner: one contribution stays within the E12 monthly allocation") {
    Scene scene;
    scene.manage(kOrganizer, Stance::Plotter);
    scene.unrest();
    REQUIRE(scene.world.set_initial_treasury(economy::AccountRef::of(kOrganizer), 24000));
    scene.world.add_honor(kOrganizer, 400);
    scene.world.set_character_skill(
        scene.head(kOrganizer), Skill::Intrigue, pat::core::Fixed32::from_int(16));
    const auto plot = scene.start();
    const auto order = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    const auto* pledge = std::get_if<cmd::ContributeToPlot>(&order->payload);
    REQUIRE(pledge != nullptr);
    CHECK(pledge->plot == plot);
    CHECK(pledge->character == scene.head(kOrganizer));
    REQUIRE(pledge->points > 0);
    const auto capacity =
        plot_capacity(scene.world, kOrganizer, pledge->kind, *scene.rules, *scene.court_rules);
    CHECK(pledge->points <= std::int64_t{capacity} * scene.rules->balance.stance_ai_contrib_share / 100);
    CHECK(pledge->money_kop == contribution_cost(pledge->kind, pledge->points, scene.rules->balance));
}

TEST_CASE("political planner: opportunists support a claimant only before the interregnum handoff") {
    Scene scene;
    scene.manage(kAlly, Stance::Opportunist);
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::PreparePlot).has_value());
    scene.vacancy();
    const auto order = choose(scene, kAlly, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    CHECK(*order == Command{kAlly, cmd::SupportClaim{scene.candidate, 1}});
    scene.vacancy(1);
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::PreparePlot).has_value());
    scene.vacancy();
    REQUIRE(scene.world.set_crisis_stance({kAlly, Stance::Loyalist, 4000, scene.world.today()}));
    CHECK_FALSE(choose(scene, kAlly, ai::GoalKind::PreparePlot).has_value());
}

TEST_CASE("political planner: protecting the house leaves only its own plot membership") {
    Scene scene;
    const auto plot = scene.start();
    REQUIRE(scene.world.add_crisis_plot_member(
        {.plot = plot, .character = scene.head(kAlly), .dynasty = kAlly, .joined = scene.world.today()}));
    scene.manage(kAlly, Stance::Loyalist);
    const auto order = choose(scene, kAlly, ai::GoalKind::ProtectSelf);
    REQUIRE(order.has_value());
    const auto* leave = std::get_if<cmd::LeavePlot>(&order->payload);
    REQUIRE(leave != nullptr);
    CHECK(leave->plot == plot);
    CHECK(leave->character == scene.head(kAlly));
    CHECK(leave->reason == cmd::LeavePlot::kVoluntary);
    scene.manage(kPlayer, Stance::Loyalist);
    CHECK_FALSE(choose(scene, kPlayer, ai::GoalKind::ProtectSelf).has_value());
}

TEST_CASE("political planner: the player's autopilot receives no political orders or direct coup") {
    Scene scene;
    const auto plot = scene.start();
    scene.unrest();
    pat::test::start_game(scene.world, kOrganizer);
    scene.manage(kOrganizer, Stance::Plotter, HouseAiMode::Autopilot);
    for (const auto goal : {ai::GoalKind::GainFavor, ai::GoalKind::PreparePlot, ai::GoalKind::ProtectSelf})
        CHECK_FALSE(choose(scene, kOrganizer, goal).has_value());
    const auto content = scene.content();
    const ai::AiView view(scene.world, kOrganizer, scene.policies, nullptr, nullptr, &content);
    runtime::PoliticalPlanner planner;
    for (const auto goal : {ai::GoalKind::GainFavor, ai::GoalKind::PreparePlot, ai::GoalKind::ProtectSelf})
        CHECK_FALSE(
            planner.materialize(view, goal, ai::object_key(ai::ObjKind::Plot, plot), CommandType::ExecuteCoup)
                .has_value());
}

TEST_CASE("political planner: a legal ready coup remains an E12 decision") {
    Scene scene;
    const auto id = scene.start();
    scene.manage(kOrganizer, Stance::Plotter);
    auto realm = scene.world.crisis().realm;
    realm.phase = realm.max_phase = kCoupWindowPhase;
    realm.phase_since = scene.world.today();
    REQUIRE(scene.world.set_crisis_realm(realm));
    auto plot = *scene.world.find_crisis_plot(id);
    plot.state = PlotState::Ready;
    plot.readiness_x100 = kMaxPointsX100;
    REQUIRE(scene.world.update_crisis_plot(plot));
    const auto content = scene.content();
    const Command coup{kOrganizer, cmd::ExecuteCoup{id}};
    REQUIRE(validate(scene.world, coup, content, CommandSource::Internal).has_value());
    CHECK_FALSE(choose(scene, kOrganizer, ai::GoalKind::PreparePlot).has_value());
    const ai::AiView view(scene.world, kOrganizer, scene.policies, nullptr, nullptr, &content);
    runtime::PoliticalPlanner planner;
    for (const auto goal : {ai::GoalKind::GainFavor, ai::GoalKind::PreparePlot, ai::GoalKind::ProtectSelf})
        CHECK_FALSE(
            planner.materialize(view, goal, ai::object_key(ai::ObjKind::Plot, id), CommandType::ExecuteCoup)
                .has_value());
}

TEST_CASE("political planner: a partial decision only consumes the allocation on actual issue") {
    Scene scene;
    scene.manage(kOrganizer, Stance::Plotter);
    scene.unrest();
    scene.world.add_honor(kOrganizer, 400);
    const auto id = scene.start();
    const auto content = scene.content();
    const auto goal = ai::GoalKind::PreparePlot;
    const ai::AiView view(scene.world, kOrganizer, scene.policies, nullptr, nullptr, &content);
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::PoliticalPlanner>()));
    runtime::DynastyAgent agent(std::move(planners));
    runtime::PlanFrame frame;
    frame.dynasty = kOrganizer;
    frame.started = scene.world.today();
    frame.goals[0] = static_cast<std::uint8_t>(goal);
    ai::Goal chosen;
    chosen.dynasty = kOrganizer;
    chosen.goal = goal;
    chosen.utility = 1000;
    const runtime::GoalSet goals{chosen};
    const auto fee = view.political_work(goal);
    REQUIRE(fee > 0);
    std::vector<Command> emitted;
    runtime::TickReservations reservations;
    WorkBudget budget;
    budget.reset(fee);
    {
        runtime::DecisionLogWriter log(budget, scene.policies.budget);
        runtime::CommandSink sink(scene.world, kOrganizer, content, reservations, emitted, log);
        runtime::PassContext context{view, scene.policies, budget, sink, log};
        context.ratings[ai::goal_index(goal)] = {1000, 1000};
        REQUIRE(agent.act(context, goals, frame) == runtime::StepResult::NeedMoreBudget);
        CHECK(frame.best_key == ai::object_key(ai::ObjKind::Plot, id));
        CHECK(context.cooldowns.empty());
        CHECK(emitted.empty());
    }
    budget.reset(fee + 100);
    runtime::DecisionLogWriter log(budget, scene.policies.budget);
    runtime::CommandSink sink(scene.world, kOrganizer, content, reservations, emitted, log);
    runtime::PassContext resumed{view, scene.policies, budget, sink, log};
    resumed.ratings[ai::goal_index(goal)] = {1000, 1000};
    REQUIRE(agent.act(resumed, goals, frame) == runtime::StepResult::Done);
    REQUIRE(emitted.size() == 1);
    CHECK(type_of(emitted.front()) == CommandType::ContributeToPlot);
    REQUIRE(log.entries().size() == 1);
    CHECK(log.entries().front().utility > 0);
    REQUIRE(resumed.cooldowns.size() == 1);
    const auto& limit = resumed.cooldowns.front();
    CHECK(limit.until == (scene.world.today() + 1).first_of_next_month() - 1);
    REQUIRE(scene.world.set_ai_cooldown(limit));
    CHECK_FALSE(choose(scene, kOrganizer, goal).has_value());
    while (scene.world.today() < limit.until)
        (void)scene.world.advance_day();
    CHECK(choose(scene, kOrganizer, goal).has_value());
}

TEST_CASE("political planner: guard access in a hidden plot cannot change a stranger's claim estimate") {
    Scene scene;
    scene.unrest();
    scene.manage(kAlly, Stance::Plotter);
    auto realm = scene.world.crisis().realm;
    realm.guard_control_x100 = kMaxPointsX100;
    REQUIRE(scene.world.set_crisis_realm(realm));
    const auto id = scene.start();
    const auto content = scene.content();
    const ai::AiView view(scene.world, kAlly, scene.policies, nullptr, nullptr, &content);
    REQUIRE_FALSE(view.plot(id).has_value());
    const auto before = view.goal_facts();
    const auto fee = view.political_work(ai::GoalKind::PreparePlot);
    const auto choice = choose(scene, kAlly, ai::GoalKind::PreparePlot);
    auto member = *scene.world.find_crisis_plot_member(id, scene.head(kOrganizer));
    member.contrib[static_cast<std::size_t>(Contribution::Access)] = 25;
    REQUIRE(scene.world.update_crisis_plot_member(member));
    REQUIRE(plot_guard_pull_x100(scene.world, id, *scene.rules) > 0);
    CHECK(view.goal_facts().best_claim == before.best_claim);
    CHECK(view.political_work(ai::GoalKind::PreparePlot) == fee);
    CHECK(choose(scene, kAlly, ai::GoalKind::PreparePlot) == choice);
}

TEST_CASE("political planner: a lawful own blood claim begins at brewing and the public strength threshold") {
    Scene scene;
    const auto stance = Stance::Opportunist;
    scene.manage(kCrown, stance);
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    scene.rules->claims.blood[0] = 35;
    scene.rules->claims.legal.fill(0);
    scene.rules->claims.support_prestige_cap = 0;
    REQUIRE(scene.world.crisis().plots.empty());
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
    scene.unrest();
    const auto content = scene.content();
    const ai::AiView view(scene.world, kCrown, scene.policies, nullptr, nullptr, &content);
    auto facts = view.goal_facts();
    runtime::PoliticalPlanner planner;
    planner.opportunities(view, scene.policies, facts);
    REQUIRE(facts.best_claim == 35);
    const auto factors = ai::factors(ai::GoalKind::PreparePlot, scene.policies.goals, facts);
    CHECK(factors.need > 0);
    CHECK(factors.opportunity > 0);
    const auto expected_work = static_cast<std::uint64_t>(scene.policies.budget.object_wu) +
                               static_cast<std::uint64_t>(scene.world.members_of(kCrown).size()) *
                                   static_cast<std::uint64_t>(scene.policies.budget.plot_wu);
    CHECK(view.political_work(ai::GoalKind::PreparePlot) == expected_work);
    const auto order = choose(scene, kCrown, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    CHECK(*order == Command{kCrown, cmd::PressClaim{scene.candidate, ClaimBasis::Blood}});
    scene.rules->claims.blood[0] = 34;
    auto below = view.goal_facts();
    planner.opportunities(view, scene.policies, below);
    CHECK(below.best_claim < scene.policies.goals.claim_strength_min);
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
    scene.rules->claims.blood[0] = 35;
    scene.policies.goals.claim_strength_min = 36;
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
    scene.policies.goals.claim_strength_min = 35;
    REQUIRE(scene.execute({*order}).applied == 1);
    REQUIRE(scene.world.find_crisis_claim(scene.candidate) != nullptr);
    CHECK(scene.world.crisis().plots.empty());
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
    const auto* position = scene.world.find_crisis_stance(kCrown);
    REQUIRE(position != nullptr);
    CHECK(position->stance == Stance::Opportunist);
}

TEST_CASE(
    "political planner: existing usable claims take precedence over an unregistered own plot candidate") {
    Scene scene;
    scene.manage(kOrganizer, Stance::Plotter);
    scene.unrest();
    auto realm = scene.world.crisis().realm;
    realm.line_house = kOrganizer;
    REQUIRE(scene.world.set_crisis_realm(realm));
    scene.rules->claims.penalty_outside_line = 0;
    const auto own = scene.person(kOrganizer, kAdultBirth, scene.head(kCrown));
    const cmd::PressClaim claim{own, ClaimBasis::Blood};
    REQUIRE(validate_claim(scene.world, kOrganizer, claim, scene.content()));
    REQUIRE(claim_strength(scene.world, own, scene.head(kCrown), scene.content()).strength_x100 >= 3500);
    const auto order = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    CHECK(*order == scene.start_order());
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    const auto fallback = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    REQUIRE(fallback.has_value());
    CHECK(
        *fallback ==
        Command{kOrganizer,
                cmd::StartPlot{PlotKind::ChangeSovereign, own, scene.head(kCrown), scene.head(kOrganizer)}});
    REQUIRE(scene.execute({*fallback}).applied == 1);
    CHECK(scene.world.find_crisis_claim(own) == nullptr);
    REQUIRE(scene.world.crisis().plots.size() == 1);
    CHECK(scene.world.crisis().plots.front().candidate == own);
}

TEST_CASE("political planner: marriage is a lawful own claim basis and blood takes precedence") {
    Scene scene;
    scene.manage(kOrganizer, Stance::Opportunist);
    scene.unrest();
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    auto realm = scene.world.crisis().realm;
    realm.line_house = kOrganizer;
    REQUIRE(scene.world.set_crisis_realm(realm));
    CharacterInit bride;
    bride.dynasty = kCrown;
    bride.birth_date = kAdultBirth;
    bride.sex = Sex::Female;
    const auto spouse = scene.world.create_character(bride);
    REQUIRE(spouse.valid());
    auto own = scene.head(kOrganizer);
    auto expected = ClaimBasis::Marriage;
    SUBCASE("marriage grounds") {
        scene.rules->claims.basis_marriage = 35;
    }
    SUBCASE("blood before marriage") {
        own = scene.person(kOrganizer, kAdultBirth, scene.head(kCrown));
        expected = ClaimBasis::Blood;
    }
    REQUIRE(scene.world.marry(own, spouse));
    const auto order = choose(scene, kOrganizer, ai::GoalKind::PreparePlot);
    REQUIRE(order.has_value());
    CHECK(*order == Command{kOrganizer, cmd::PressClaim{own, expected}});
}

TEST_CASE("political planner: lawful own claims respect eligibility and public claim limits") {
    Scene scene;
    scene.manage(kCrown, Stance::Opportunist);
    scene.unrest();
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    SUBCASE("no lawful grounds") {
        scene.rules->claims.basis_kin_max_degree = 0;
    }
    SUBCASE("house claim slots are full") {
        scene.rules->claims.basis_max_per_house = 0;
    }
    SUBCASE("candidate is dead") {
        REQUIRE(scene.world.die(scene.candidate, CauseOfDeath::Illness));
    }
    SUBCASE("loyalists do not file claims") {
        scene.manage(kCrown, Stance::Loyalist);
    }
    SUBCASE("opportunists do not prepare claims in a calm phase") {
        scene.manage(kCrown, Stance::Opportunist);
        auto realm = scene.world.crisis().realm;
        realm.phase = realm.max_phase = 0;
        REQUIRE(scene.world.set_crisis_realm(realm));
    }
    const auto content = scene.content();
    const ai::AiView view(scene.world, kCrown, scene.policies, nullptr, nullptr, &content);
    auto facts = view.goal_facts();
    runtime::PoliticalPlanner planner;
    planner.opportunities(view, scene.policies, facts);
    CHECK(facts.best_claim < scene.policies.goals.claim_strength_min);
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
}

TEST_CASE("political planner: hidden foreign guard access cannot supply an own force claim") {
    Scene scene;
    const auto id = scene.start();
    scene.unrest();
    scene.manage(kCrown, Stance::Plotter);
    REQUIRE(scene.world.set_crisis_claim_support({kAlly, scene.candidate, scene.world.today()}));
    REQUIRE(scene.world.remove_crisis_claim(scene.candidate));
    auto realm = scene.world.crisis().realm;
    realm.guard_control_x100 = kMaxPointsX100;
    REQUIRE(scene.world.set_crisis_realm(realm));
    scene.rules->claims.basis_kin_max_degree = 0;
    scene.rules->claims.blood.fill(0);
    scene.rules->claims.legal.fill(0);
    scene.rules->claims.support_prestige_cap = 0;
    scene.rules->claims.basis_force_supporters = 1;
    scene.rules->claims.support_guard_k_pm = 10000;
    scene.rules->claims.support_guard_cap = 100;
    const auto content = scene.content();
    const ai::AiView view(scene.world, kCrown, scene.policies, nullptr, nullptr, &content);
    const auto fee = view.political_work(ai::GoalKind::PreparePlot);
    auto before = view.goal_facts();
    runtime::PoliticalPlanner planner;
    planner.opportunities(view, scene.policies, before);
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
    auto member = *scene.world.find_crisis_plot_member(id, scene.head(kOrganizer));
    member.contrib[static_cast<std::size_t>(Contribution::Access)] = 100;
    REQUIRE(scene.world.update_crisis_plot_member(member));
    const cmd::PressClaim force{scene.candidate, ClaimBasis::Force};
    REQUIRE(validate_claim(scene.world, kCrown, force, content));
    REQUIRE(claim_strength(scene.world, scene.candidate, scene.head(kCrown), content).strength_x100 >= 3500);
    auto after = view.goal_facts();
    planner.opportunities(view, scene.policies, after);
    CHECK(after.best_claim == before.best_claim);
    CHECK(view.political_work(ai::GoalKind::PreparePlot) == fee);
    CHECK_FALSE(choose(scene, kCrown, ai::GoalKind::PreparePlot).has_value());
}
