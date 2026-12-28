#include "pat/core/fixed.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/dynasty_agent.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/reasons.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <utility>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
using ai::Archetype;
using ai::GoalKind;
using pat::core::Fixed32;
using pat::test::dynasty_ai::Fixture;
namespace runtime = pat::sim::ai::runtime;

ai::GoalFacts example() {
    ai::GoalFacts facts;
    facts.best_office = 40;
    facts.free_adults = 1;
    facts.heir_age = 20;
    facts.best_match = 70;
    facts.treasury = 1'800'000;
    facts.monthly_cost = 500'000;
    facts.payback_months = 30;
    facts.favor_x100 = 5500;
    facts.gift = true;
    facts.suspicion_x100 = 1000;
    facts.stance = crisis::Stance::Opportunist;
    facts.phase = 1;
    facts.best_claim = 35;
    facts.max_unrest_raw = Fixed32::from_int(25).raw();
    facts.militia = true;
    facts.costs = {{{5, 30000}, {3, 5000}, {3, 0}, {2, 30000}, {2, 30000}, {3, 0}, {5, 0}}};
    return facts;
}

struct Pass {
    ai::AiView view;
    CommandContent content;
    WorkBudget wu;
    runtime::TickReservations reservations;
    std::vector<Command> commands;
    runtime::DecisionLogWriter log;
    runtime::CommandSink out;
    runtime::PassContext context;
    runtime::DynastyAgent agent;
    runtime::GoalSet goals;
    explicit Pass(Fixture& f, std::uint8_t tier = 1, std::uint64_t seed = 0)
        : view(f.world, DynastyId(0), f.rules), content(f.content()),
          out(f.world, DynastyId(0), content, reservations, commands, log),
          context{view, f.rules, wu, out, log, seed, tier} {
        wu.reset(10000);
    }
    void decide(const ai::GoalFacts& facts) {
        runtime::Knowledge knowledge;
        knowledge.facts = facts;
        agent.deliberate(context, knowledge, goals);
    }
};

TEST_CASE("ai reasons: distinct terms retain the journal's magnitude order") {
    economy::Breakdown details;
    details.begin(ai::term::kUtility, economy::Unit::Score, 1000);
    const auto first = details.add_term(economy::kRootNode, ai::term::kBase, 10);
    const auto largest = details.add_term(economy::kRootNode, ai::term::kArchetype, -30);
    const auto second = details.add_term(economy::kRootNode, ai::term::kBias, 20);
    (void)details.add_term(economy::kRootNode, ai::term::kAttention, -5);
    CHECK(ai::strongest_terms(details) == std::array{largest, second, first});
    CHECK(ai::top_terms(details) == std::array{ai::TopTerm{ai::term::kArchetype, -30},
                                               ai::TopTerm{ai::term::kBias, 20},
                                               ai::TopTerm{ai::term::kBase, 10}});
}

TEST_CASE("ai reasons: stronger insertions preserve canonical ties and keep the first three") {
    economy::Breakdown details;
    details.begin(ai::term::kUtility, economy::Unit::Score, 0);
    const auto first = details.add_term(economy::kRootNode, ai::term::kBase, 5);
    const auto second = details.add_term(economy::kRootNode, ai::term::kArchetype, -5);
    const auto third = details.add_term(economy::kRootNode, ai::term::kDifficulty, 5);
    (void)details.add_term(economy::kRootNode, ai::term::kBias, -5);
    CHECK(ai::strongest_terms(details) == std::array{first, second, third});
    const auto stronger = details.add_term(economy::kRootNode, ai::term::kAttention, 9);
    CHECK(ai::strongest_terms(details) == std::array{stronger, first, second});
}

TEST_CASE("ai reasons: empty, root-only and zero terms leave explicit empty slots") {
    economy::Breakdown details;
    const std::array empty{economy::kNoNode, economy::kNoNode, economy::kNoNode};
    CHECK(ai::strongest_terms(details) == empty);
    CHECK(ai::top_terms(details) == std::array<ai::TopTerm, 3>{});
    details.begin(ai::term::kUtility, economy::Unit::Score, INT64_MAX);
    CHECK(ai::strongest_terms(details) == empty);
    (void)details.add_term(economy::kRootNode, ai::term::kBase, 0);
    CHECK(ai::strongest_terms(details) == empty);
    const auto one = details.add_term(economy::kRootNode, ai::term::kAttention, -1);
    (void)details.add_term(economy::kRootNode, ai::term::kBias, 0);
    CHECK(ai::strongest_terms(details) == std::array{one, economy::kNoNode, economy::kNoNode});
    CHECK(ai::top_terms(details) ==
          std::array{ai::TopTerm{ai::term::kAttention, -1}, ai::TopTerm{}, ai::TopTerm{}});
}

TEST_CASE("ai reasons: direct-only selection excludes descendants without changing canonical order") {
    economy::Breakdown details;
    details.begin(ai::term::kUtility, economy::Unit::Score, 0);
    const auto parent = details.add_term(economy::kRootNode, ai::term::kBase, 4);
    const auto child = details.add_term(parent, ai::term::kArchetype, -100);
    const auto largest_direct = details.add_term(economy::kRootNode, ai::term::kBias, 20);
    const auto second_direct = details.add_term(economy::kRootNode, ai::term::kAttention, -10);
    CHECK(ai::strongest_terms(details) == std::array{child, largest_direct, second_direct});
    CHECK(ai::strongest_terms(details, true) == std::array{largest_direct, second_direct, parent});
}

TEST_CASE("ai reasons: full-width magnitudes include INT64_MIN and log values saturate safely") {
    economy::Breakdown details;
    details.begin(ai::term::kUtility, economy::Unit::Score, 0);
    const auto positive = details.add_term(economy::kRootNode, ai::term::kBase, INT64_MAX);
    const auto less_positive = details.add_term(economy::kRootNode, ai::term::kBias, INT64_MAX - 1);
    const auto negative = details.add_term(economy::kRootNode, ai::term::kAttention, INT64_MIN);
    (void)details.add_term(economy::kRootNode, ai::term::kLoss, INT32_MIN);
    CHECK(ai::strongest_terms(details) == std::array{negative, positive, less_positive});
    CHECK(ai::top_terms(details) == std::array{ai::TopTerm{ai::term::kAttention, INT32_MIN},
                                               ai::TopTerm{ai::term::kBase, INT32_MAX},
                                               ai::TopTerm{ai::term::kBias, INT32_MAX}});

    details.begin(ai::term::kUtility, economy::Unit::Score, 0);
    const auto minimum = details.add_term(economy::kRootNode, ai::term::kBase, INT32_MIN);
    const auto maximum = details.add_term(economy::kRootNode, ai::term::kBias, INT32_MAX);
    const auto above =
        details.add_term(economy::kRootNode, ai::term::kAttention, static_cast<std::int64_t>(INT32_MAX) + 1);
    CHECK(ai::strongest_terms(details) == std::array{minimum, above, maximum});
    CHECK(ai::top_terms(details) == std::array{ai::TopTerm{ai::term::kBase, INT32_MIN},
                                               ai::TopTerm{ai::term::kAttention, INT32_MAX},
                                               ai::TopTerm{ai::term::kBias, INT32_MAX}});
}

TEST_CASE("ai utility: the seven net scores and both integer breakdowns match the design") {
    auto rules = ai::AiRules::defaults();
    rules.goals.match_norm = 100;  // Preserve the original arithmetic example's scale.
    const auto facts = example();
    for (const auto kind : {Archetype::Ambitious, Archetype::Steward}) {
        const ai::DecisionRules input{rules, kind, ai::Difficulty::Realistic, 878};
        const auto expected = kind == Archetype::Ambitious ? std::array{368, 140, 114, 115, 70, 186, 150}
                                                           : std::array{144, 140, 194, 70, 130, 42, 225};
        for (std::uint8_t number = 1; number <= ai::kLastGoalKind; ++number) {
            CAPTURE(static_cast<int>(number));
            const auto goal = static_cast<GoalKind>(number);
            const auto i = ai::goal_index(goal);
            economy::Breakdown details;
            const auto terms = ai::factors(goal, rules.goals, facts);
            const auto utility = ai::goal_utility(input, goal, terms, facts.costs[i], 0, true, &details);
            CHECK(utility.net == expected[i]);
            CHECK(details.root().code == ai::term::kUtility);
            CHECK(details.total() == utility.rank);
            CHECK(details.is_consistent());
            CHECK(utility == ai::goal_utility(input, goal, terms, facts.costs[i], 0, true));
            const ai::Candidate candidate{
                ai::object_key(ai::ObjKind::Person, 2), 3, 791, true, true, {3, 1999}};
            const auto score = ai::candidate_score(input, utility.net, candidate, &details);
            CHECK(details.root().code == ai::term::kCandidate);
            CHECK(details.total() == score);
            CHECK(details.is_consistent());
            CHECK(score == ai::candidate_score(input, utility.net, candidate));
        }
    }
}

TEST_CASE("ai utility: the real marriage scale saturates at twenty and admits a positive candidate") {
    const auto rules = ai::AiRules::defaults();
    REQUIRE(rules.goals.match_norm == 20);
    ai::GoalFacts facts;
    facts.free_adults = 1;
    facts.heir_age = 20;
    for (const auto& [value, expected] : std::array{std::pair{-1, 0},
                                                    std::pair{0, 0},
                                                    std::pair{1, 50},
                                                    std::pair{19, 950},
                                                    std::pair{20, 1000},
                                                    std::pair{21, 1000}}) {
        facts.best_match = value;
        CHECK(ai::match_opportunity(rules.goals, value) == expected);
        CHECK(ai::factors(GoalKind::SecureLine, rules.goals, facts).opportunity == expected);
    }
    facts.best_match = rules.goals.match_norm;
    const ai::ActionCost cost{ai::attention_cost(rules.command_costs, CommandType::SendMarriageEnvoy), 5000};
    const ai::DecisionRules input{rules, Archetype::Ambitious, ai::Difficulty::Realistic, 0};
    const auto utility = ai::goal_utility(
        input, GoalKind::SecureLine, ai::factors(GoalKind::SecureLine, rules.goals, facts), cost, 0, false);
    REQUIRE(utility.net > rules.goals.min_utility);
    const ai::Candidate candidate{ai::object_key(ai::ObjKind::Person, 2),
                                  static_cast<std::uint16_t>(CommandType::SendMarriageEnvoy),
                                  ai::match_opportunity(rules.goals, facts.best_match),
                                  false,
                                  false,
                                  cost};
    CHECK(ai::candidate_score(input, utility.net, candidate) > 0);
}

TEST_CASE("ai utility: limits, signed truncation, independent noise and stable ties") {
    auto rules = ai::AiRules::defaults();
    ai::GoalFacts facts;
    CHECK((ai::factors(GoalKind::GrowWealth, rules.goals, facts) == ai::Factors{0, 0}));
    facts.monthly_cost = 1;
    facts.treasury = -1;
    facts.payback_months = 1;
    CHECK((ai::factors(GoalKind::GrowWealth, rules.goals, facts) == ai::Factors{1000, 1000}));
    facts.offices = 99;
    facts.best_office = std::numeric_limits<int>::max();
    CHECK((ai::factors(GoalKind::GainOffice, rules.goals, facts) == ai::Factors{0, 1000}));
    facts.stance = crisis::Stance::Plotter;
    facts.phase = 2;
    facts.best_claim = 34;
    CHECK(ai::factors(GoalKind::PreparePlot, rules.goals, facts).opportunity == 0);
    facts.best_claim = 35;
    CHECK(ai::factors(GoalKind::PreparePlot, rules.goals, facts).opportunity == 1000);
    facts.best_match = 20;
    CHECK(ai::factors(GoalKind::SecureLine, rules.goals, facts).need == 1000);
    facts.heir_age = 15;
    CHECK(ai::factors(GoalKind::SecureLine, rules.goals, facts).need == 600);
    facts.heir_age = 16;
    CHECK(ai::factors(GoalKind::SecureLine, rules.goals, facts).need == 200);
    const ai::DecisionRules input{rules, Archetype::Ambitious, ai::Difficulty::Realistic, 79};
    const auto a = ai::object_key(ai::ObjKind::Person, 1);
    const auto b = ai::object_key(ai::ObjKind::Person, 2);
    const auto noise = ai::keyed_noise(input, a);
    (void)ai::keyed_noise(input, b);
    CHECK(ai::keyed_noise(input, a) == noise);
    CHECK(noise <= rules.difficulty[1].noise_pm);
    CHECK(noise >= -rules.difficulty[1].noise_pm);
    rules.difficulty[1].noise_pm = 0;
    const auto low = ai::goal_utility(input, GoalKind::SecureLine, {}, {1, 1999}, 0, true);
    CHECK(low.net == -11);
    CHECK(low.rank == -12);
    CHECK(ai::goal_utility(input, GoalKind::SecureLine, {1200, 1100}, {}, 9999, false).net == 1500);
    CHECK(ai::goal_utility(input, GoalKind::SecureLine, {}, {0, INT64_MAX}, 0, false).net ==
          -ai::kMaxUtility);
    ai::Frame best;
    CHECK_FALSE(ai::better_candidate(0, a, 1, best));
    best.best_key = b;
    best.best_tag = 5;
    best.best_score = 10;
    CHECK(ai::better_candidate(10, a, 6, best));
    CHECK(ai::better_candidate(10, b, 4, best));
    CHECK_FALSE(ai::better_candidate(10, b, 6, best));
    CHECK_FALSE(ai::better_candidate(9, a, 1, best));
}

TEST_CASE("ai utility: four personalities choose four distinct priorities from identical facts") {
    Fixture f;
    f.enable();
    f.rules.goals.match_norm = 100;  // These exact priorities use the original arithmetic example.
    f.rules.difficulty[1].noise_pm = 0;
    const auto facts = example();
    auto choose = [&](Archetype kind, GoalKind first, GoalKind second) {
        auto row = *f.world.find_ai_agent(DynastyId(0));
        row.archetype = kind;
        REQUIRE(f.world.set_ai_agent(row));
        Pass pass(f);
        pass.decide(facts);
        REQUIRE(pass.goals.size() == 2);
        CHECK(pass.goals[0].goal == first);
        CHECK(pass.goals[1].goal == second);
        runtime::PlanFrame frame;
        CHECK(pass.agent.act(pass.context, pass.goals, frame) == runtime::StepResult::Nothing);
        pass.agent.explain(pass.context, frame);
        REQUIRE(pass.log.entries().size() == 4);
        CHECK(pass.log.entries()[0].outcome == ai::Outcome::GoalChanged);
        CHECK(pass.log.entries()[0].top[0].code != 0);
        CHECK(pass.commands.empty());
    };
    choose(Archetype::Ambitious, GoalKind::GainOffice, GoalKind::PreparePlot);
    choose(Archetype::Steward, GoalKind::KeepOrder, GoalKind::GrowWealth);
    choose(Archetype::Warrior, GoalKind::KeepOrder, GoalKind::GainOffice);
    choose(Archetype::Loyalist, GoalKind::GainOffice, GoalKind::KeepOrder);
}

TEST_CASE("ai utility: minimum hold, near ties, bias expiry, exact threshold and restricted tier") {
    Fixture f;
    f.enable();
    f.rules.goals.match_norm = 100;  // Keep the existing near-tie and admission boundaries explicit.
    f.rules.difficulty[1].noise_pm = 0;
    ai::Goal held;
    held.dynasty = DynastyId(0);
    held.goal = GoalKind::GainOffice;
    held.flags = ai::kGoalCurrent;
    held.held_since = f.world.today() - 13;
    REQUIRE(f.world.set_ai_goal(held));
    ai::GoalFacts facts;
    facts.best_office = 20;
    auto first = [&](int match, GoalKind expected) {
        facts.best_match = match;
        Pass pass(f, 2);
        pass.decide(facts);
        REQUIRE(pass.goals.size() == 1);
        CHECK(pass.goals[0].goal == expected);
    };
    first(90, GoalKind::GainOffice);
    held.held_since = f.world.today() - 14;
    REQUIRE(f.world.set_ai_goal(held));
    for (auto match : {23, 21, 24, 25, 22, 25}) {
        first(match, GoalKind::GainOffice);
    }
    first(26, GoalKind::SecureLine);
    held.bias_pm = 500;
    held.bias_until = f.world.today() + 1;
    REQUIRE(f.world.set_ai_goal(held));
    first(26, GoalKind::GainOffice);
    held.bias_until = f.world.today();
    REQUIRE(f.world.set_ai_goal(held));
    first(26, GoalKind::SecureLine);
    facts.best_match = 5;
    Pass limited(f, 3);
    limited.decide(facts);
    CHECK(limited.goals.empty());
    REQUIRE(limited.context.explanations.size() == 1);
    CHECK(limited.context.explanations.front().outcome == ai::Outcome::Declined);
}

TEST_CASE("ai utility: a commitment survives every keyed roll until the actual floor or time limit") {
    Fixture f;
    f.enable();
    f.rules.goals.match_norm = 100;  // Isolate commitment thresholds from profile calibration.
    ai::GoalFacts facts;
    facts.best_office = 20;
    facts.best_match = 90;
    const auto key = ai::object_key(ai::ObjKind::Person, 3);
    const auto today = f.world.today();
    auto check = [&](std::uint64_t seed, std::int32_t initial, int days, bool keep) {
        Pass pass(f, 2, seed);
        pass.context.commitment = {
            static_cast<std::uint8_t>(GoalKind::GainOffice), key, today - days, initial};
        pass.decide(facts);
        REQUIRE(pass.goals.size() == 1);
        CHECK(pass.goals.front().goal == (keep ? GoalKind::GainOffice : GoalKind::SecureLine));
        CHECK(((pass.goals.front().flags & ai::kGoalCommitted) != 0) == keep);
        CHECK((pass.context.commitment.object == key) == keep);
        REQUIRE_FALSE(pass.context.explanations.empty());
        CHECK(pass.context.explanations.front().reason == (keep ? 7 : 13));
    };
    for (std::uint64_t seed = 0; seed < 32; ++seed) {
        check(seed, 448, 364, true);
    }
    check(0, 450, 364, false);
    check(0, 448, 365, false);
}

TEST_CASE("ai utility: cooldown is specific to both goal and object, no AP charged for skipped work") {
    Fixture f;
    f.enable();
    const auto key = ai::object_key(ai::ObjKind::Person, 3);
    Pass pass(f);
    REQUIRE(runtime::defer_object(pass.context, GoalKind::SecureLine, key, 100));
    REQUIRE(runtime::defer_object(pass.context, GoalKind::SecureLine, key, 20));
    REQUIRE(pass.context.cooldowns.size() == 1);
    auto cd = pass.context.cooldowns.front();
    REQUIRE(f.world.set_ai_cooldown(cd));
    CHECK(pass.view.cooling_down(GoalKind::SecureLine, key));
    CHECK_FALSE(pass.view.cooling_down(GoalKind::GainOffice, key));
    CHECK_FALSE(pass.view.cooling_down(GoalKind::SecureLine, ai::object_key(ai::ObjKind::Person, 4)));
    ai::Frame frame;
    int evaluations = 0;
    auto evaluate = [&]() -> std::optional<ai::Candidate> {
        ++evaluations;
        return std::nullopt;
    };
    CHECK(runtime::consider(pass.context, GoalKind::SecureLine, frame, key, 30, evaluate));
    CHECK(evaluations == 0);
    CHECK(pass.wu.used() == 0);
    CHECK(pass.out.spent() == 0);
    CHECK(frame.cursor == key);
    cd.until = f.world.today();
    REQUIRE(f.world.set_ai_cooldown(cd));
    CHECK_FALSE(pass.view.cooling_down(GoalKind::SecureLine, key));
}

struct Education final : runtime::Planner {
    ai::PlannerId id() const override { return ai::PlannerId::Dynasty; }
    std::span<const GoalKind> goals() const override {
        static constexpr std::array supported{GoalKind::SecureLine};
        return supported;
    }
    void opportunities(const ai::AiView&, const ai::AiRules&, ai::GoalFacts& facts) const override {
        facts.best_match = 90;
    }
    runtime::StepResult step(runtime::PassContext& context, GoalKind goal, ai::Frame& frame) override {
        for (std::uint32_t i = 0; i < 3; ++i) {
            const auto key = ai::object_key(ai::ObjKind::Person, i);
            const auto score = [i]() -> std::optional<ai::Candidate> {
                return ai::Candidate{0,
                                     static_cast<std::uint16_t>(CommandType::SetEducation),
                                     i == 1 ? 990 : 240,
                                     false,
                                     false,
                                     {}};
            };
            if (!runtime::consider(context, goal, frame, key, 30, score)) {
                return runtime::StepResult::NeedMoreBudget;
            }
        }
        return runtime::StepResult::Done;
    }
    std::optional<runtime::Plan>
    materialize(const ai::AiView&, GoalKind, std::uint64_t object, CommandType tag) const override {
        if (tag != CommandType::SetEducation || ai::object_kind(object) != ai::ObjKind::Person) {
            return std::nullopt;
        }
        return runtime::Plan{
            cmd::SetEducation{CharacterId(3), static_cast<std::uint8_t>(ai::object_id(object) + 1), {}},
            true};
    }
};

void install(Simulation& simulation, const ai::AiRules& rules) {
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<Education>()));
    CHECK_FALSE(planners.add(std::make_unique<Education>()));
    runtime::AgentRegistry agents;
    REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
    ai::install_ai_systems(simulation, std::make_shared<const ai::AiRules>(rules), std::move(agents));
}

TEST_CASE("ai utility: planner resumes by key through a save, validates and commits the same command once") {
    Fixture f;
    f.enable();
    auto other = *f.world.find_ai_agent(DynastyId(1));
    other.due = f.world.today() + 60;
    REQUIRE(f.world.set_ai_agent(other));
    Simulation fast(f.world);
    install(fast, f.rules);
    (void)fast.tick();
    REQUIRE(fast.pending_internal().size() == 2);
    const auto expected = fast.pending_internal().front();
    REQUIRE(type_of(expected) == CommandType::SetEducation);
    const auto best_key = ai::object_key(ai::ObjKind::Person, 1);
    const auto& outcome = std::get<cmd::AgentDeliberated>(fast.pending_internal().back().payload);
    CHECK(outcome.commit_object == best_key);
    REQUIRE(outcome.goals.size() == 1);
    CHECK((outcome.goals[0].flags & ai::kGoalCommitted) != 0);
    CHECK(outcome.commit_utility == outcome.goals.front().utility);

    f.rules.budget.quota_wu = 225;
    f.rules.budget.carry_pm = 0;
    Simulation slow(f.world);
    install(slow, f.rules);
    for (std::uint32_t i = 0; i < 2; ++i) {
        (void)slow.tick();
        REQUIRE(slow.pending_internal().size() == 1);
        const auto& partial = std::get<cmd::AgentDeliberated>(slow.pending_internal().front().payload);
        REQUIRE(partial.outcome == cmd::AgentPassOutcome::Partial);
        CHECK(partial.frame.cursor == ai::object_key(ai::ObjKind::Person, i));
        CHECK(partial.frame.planner == ai::PlannerId::Dynasty);
        CHECK(partial.commit_goal == 0);
    }
    auto saved = deserialize_save(serialize_save(slow.world(), slow.pending_internal()));
    REQUIRE(saved.has_value());
    Simulation loaded(f.world);
    install(loaded, f.rules);
    loaded.restore_state(std::move(saved.value().world), std::move(saved.value().pending_internal));
    for (int day = 3; day <= 5; ++day) {
        (void)slow.tick();
        (void)loaded.tick();
        REQUIRE(loaded.last_report().internal_commands.rejected == 0);
        CHECK(loaded.world().compute_hash() == slow.world().compute_hash());
        CHECK(std::ranges::equal(loaded.pending_internal(), slow.pending_internal()));
        CHECK(loaded.world().rng().save() == fast.world().rng().save());
        if (day == 4) {
            REQUIRE(loaded.pending_internal().size() == 2);
            CHECK(loaded.pending_internal().front() == expected);
            const auto& done = std::get<cmd::AgentDeliberated>(loaded.pending_internal().back().payload);
            CHECK(done.outcome == cmd::AgentPassOutcome::Complete);
            CHECK(done.commit_object == best_key);
            CHECK(done.ap == outcome.ap);
        }
    }
    CHECK(loaded.world().find_ai_agent(DynastyId(0))->commit_object == best_key);
    CHECK(ai::check_ai_invariants(loaded.world(), f.rules).empty());
}
}  // namespace
