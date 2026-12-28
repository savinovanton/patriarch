#include "pat/core/assert.hpp"
#include "pat/core/log.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/commands.hpp"
#include "pat/sim/army/province_graph.hpp"
#include "pat/sim/command_log.hpp"
#include "pat/sim/replay.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>

#include "ai_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {
using pat::test::dynasty_ai::Fixture;

class ExampleAgent final : public runtime::Agent {
public:
    bool invalid = false;
    bool reserve = false;
    bool partial = false;
    bool emit_command = true;
    bool explain_undated = false;
    bool goal_metadata = false;
    mutable std::vector<std::uint8_t> phases;
    ai::AgentKind kind() const override { return ai::AgentKind::Dynasty; }
    void perceive(runtime::PassContext& context, runtime::Knowledge& knowledge) override {
        phases.push_back(1);
        for (auto house : context.view.houses()) {
            knowledge.houses.push_back(*context.view.house(house));
        }
    }
    void deliberate(runtime::PassContext&, const runtime::Knowledge&, runtime::GoalSet&) override {
        phases.push_back(2);
    }
    runtime::StepResult
    act(runtime::PassContext& context, const runtime::GoalSet&, runtime::PlanFrame& frame) override {
        phases.push_back(3);
        if (!emit_command) {
            return runtime::StepResult::Nothing;
        }
        if (invalid) {
            CHECK(context.out.emit(cmd::AdjustHonor{DynastyId(999), 1}) == runtime::EmitResult::Rejected);
        }
        const auto other = context.view.house(DynastyId(2));
        REQUIRE(other.has_value());
        CHECK_FALSE(other->treasury.has_value());
        CHECK_FALSE(other->suspicion.has_value());
        const std::array<runtime::Reservation, 1> shared{{{ai::ObjKind::Person, 2}}};
        const auto resources =
            reserve ? std::span<const runtime::Reservation>(shared) : std::span<const runtime::Reservation>{};
        (void)context.out.emit(
            cmd::SetEducation{CharacterId(3 + context.view.viewer().value()),
                              static_cast<std::uint8_t>(1 + other->wealth),
                              CharacterId{}},
            goal_metadata ? static_cast<std::uint8_t>(ai::GoalKind::SecureLine) : 0,
            goal_metadata ? ai::object_key(ai::ObjKind::Person, 3 + context.view.viewer().value()) : 0,
            resources);
        if (partial) {
            frame.goals[0] = 2;
            return runtime::StepResult::NeedMoreBudget;
        }
        return runtime::StepResult::Done;
    }
    void explain(runtime::PassContext& context, const runtime::PlanFrame&) const override {
        phases.push_back(4);
        if (explain_undated) {
            ai::LogEntry entry;
            entry.outcome = ai::Outcome::Held;
            entry.reason = 11;
            REQUIRE(context.log.append(entry));
        }
    }
};

std::vector<Command> run(Fixture& fixture, ExampleAgent& agent, std::span<const DynastyId> selected) {
    // The registry owns the adapter, while this forwarding object lets the test inspect the stub.
    class Forward final : public runtime::Agent {
        ExampleAgent& target_;

    public:
        explicit Forward(ExampleAgent& target) : target_(target) {}
        ai::AgentKind kind() const override { return target_.kind(); }
        void perceive(runtime::PassContext& c, runtime::Knowledge& k) override { target_.perceive(c, k); }
        void deliberate(runtime::PassContext& c, const runtime::Knowledge& k, runtime::GoalSet& g) override {
            target_.deliberate(c, k, g);
        }
        runtime::StepResult
        act(runtime::PassContext& c, const runtime::GoalSet& g, runtime::PlanFrame& f) override {
            return target_.act(c, g, f);
        }
        void explain(runtime::PassContext& c, const runtime::PlanFrame& f) const override {
            target_.explain(c, f);
        }
    };
    runtime::AgentRegistry registry;
    REQUIRE(registry.add(std::make_unique<Forward>(agent)));
    CHECK_FALSE(registry.add(std::make_unique<Forward>(agent)));
    pat::core::Arena scratch;
    WorkBudget budget;
    budget.reset(100000);
    SerialExecutor executor;
    std::vector<Command> emitted;
    TickContext tick{fixture.world.today(), {}, 0, scratch, budget, executor, emitted};
    runtime::run_passes(fixture.world, selected, registry, fixture.rules, fixture.content(), tick);
    return emitted;
}
}  // namespace

TEST_CASE("ai framework: lifecycle queues commands and records emission bugs without logging invalid input") {
    Fixture f;
    f.enable();
    ExampleAgent agent;
    agent.invalid = true;
    pat::core::ScopedAssertHandler handler([](const pat::core::AssertInfo&) {});
    pat::core::ScopedLogCapture capture;
    const auto assertions = pat::core::assert_failure_count();
    const std::array selected{DynastyId(0)};
    const auto hash = f.world.compute_hash();
    const auto commands = run(f, agent, selected);
    CHECK(f.world.compute_hash() == hash);
    CHECK(agent.phases == std::vector<std::uint8_t>{1, 2, 3, 4});
    REQUIRE(commands.size() == 2);
    CHECK(type_of(commands[0]) == CommandType::SetEducation);
    CHECK(type_of(commands[1]) == CommandType::AgentDeliberated);
    CommandLog log;
    (void)f.world.advance_day();
    const auto stats = process_commands(f.world, commands, CommandSource::Internal, log, f.content());
    CHECK(stats.applied == 2);
    CHECK(stats.rejected == 0);
    CHECK(log.size() == 2);
    CHECK(f.world.ai().meta.emit_rejected == 1);
#if PAT_ASSERTS_ENABLED
    CHECK(pat::core::assert_failure_count() == assertions + 1);
#else
    CHECK(pat::core::assert_failure_count() == assertions);
#endif
    CHECK(f.world.ai().meta.race_rejected == 0);
    CHECK(f.world.ai().meta.passes == 1);
    REQUIRE(f.world.ai_log_of(DynastyId(0)).size() == 2);
    CHECK(f.world.ai_log_of(DynastyId(0))[0].reason == 9);
    pat::test::require_valid(f.world);
}

TEST_CASE("ai framework: reservations resolve by tier due and dynasty independent of input order") {
    Fixture first;
    first.enable();
    Fixture second = first;
    ExampleAgent a;
    a.reserve = true;
    ExampleAgent b;
    b.reserve = true;
    const std::array ascending{DynastyId(0), DynastyId(1)};
    const std::array descending{DynastyId(1), DynastyId(0), DynastyId(0)};
    const auto x = run(first, a, ascending);
    const auto y = run(second, b, descending);
    CHECK(x == y);
    REQUIRE(x.size() == 3);
    CHECK(x[0].actor == DynastyId(0));
    CommandLog log;
    (void)first.world.advance_day();
    const auto stats = process_commands(first.world, x, CommandSource::Internal, log, first.content());
    CHECK(stats.rejected == 0);
    CHECK(first.world.ai().meta.emit_rejected == 0);
    REQUIRE(first.world.ai_log_of(DynastyId(1)).size() == 1);
    CHECK(first.world.ai_log_of(DynastyId(1))[0].reason == 4);
    // Promotion changes the deterministic winner.
    auto row = *second.world.find_ai_agent(DynastyId(0));
    row.base_tier = 3;
    row.tier = 3;
    REQUIRE(second.world.set_ai_agent(row));
    const auto promoted = run(second, b, descending);
    REQUIRE(promoted.size() == 3);
    CHECK(promoted[0].actor == DynastyId(1));
}

TEST_CASE("ai framework: real ticks commit completions and classify races with source dates") {
    bool partial = false;
    bool empty = false;
    bool kill_target = false;
    std::int32_t period = 7;
    SUBCASE("complete pass uses the tier period") {}
    SUBCASE("a one-day tier period is due on its commit boundary") {
        period = 1;
    }
    SUBCASE("partial frame is due on the next day") {
        partial = true;
    }
    SUBCASE("empty journal still has the previous tick as its pass date") {
        empty = true;
    }
    SUBCASE("a dead target records the race on the next boundary without an invalid cooldown") {
        kill_target = true;
    }

    class TestSystem final : public System {
        std::shared_ptr<const ai::AiRules> rules_;
        runtime::AgentRegistry registry_;
        bool kill_target_;

    public:
        TestSystem(std::shared_ptr<const ai::AiRules> options,
                   bool partial_pass,
                   bool empty_pass,
                   bool kill_before_apply)
            : rules_(std::move(options)), kill_target_(kill_before_apply) {
            auto agent = std::make_unique<ExampleAgent>();
            agent->partial = partial_pass;
            agent->emit_command = !empty_pass;
            agent->explain_undated = !empty_pass;
            agent->goal_metadata = true;
            REQUIRE(registry_.add(std::move(agent)));
        }
        std::string_view name() const override { return "test.ai.framework"; }
        Cadence cadence() const override { return Cadence::Daily; }
        void run(World& world, TickContext& tick) override {
            if (tick.tick_index == 1) {
                // The command is queued before the agent's still-valid emission. Both are applied
                // at the following real boundary, so shared validation rejects the stale candidate.
                if (kill_target_) {
                    tick.emit({{}, cmd::Die{CharacterId(3), CauseOfDeath::Illness}});
                }
                const std::array selected{DynastyId(0)};
                runtime::run_passes(
                    world, selected, registry_, *rules_, CommandContent{.ai = rules_.get()}, tick);
            } else {
                runtime::queue_command_rejections(world, tick);
            }
        }
    };
    Fixture f;
    f.rules.schedule.tier1_days = period;
    f.enable();
    const auto start = f.world.today();
    auto rules = std::make_shared<const ai::AiRules>(f.rules);
    Simulation simulation(f.world, SimulationConfig{.ai_rules = rules});
    simulation.add_system(std::make_unique<TestSystem>(rules, partial, empty, kill_target));

    (void)simulation.tick();
    const Date passed_on = start + 1;  // N: perceive/act/explain, then queue for the next boundary.
    CHECK(simulation.world().today() == passed_on);
    CHECK(simulation.world().ai().meta.passes == 0);
    CHECK(simulation.command_log().size() == 0);
    const auto pending = simulation.pending_internal();
    const auto completion = std::ranges::find_if(
        pending, [](const Command& command) { return type_of(command) == CommandType::AgentDeliberated; });
    REQUIRE(completion != pending.end());
    const auto& result = std::get<cmd::AgentDeliberated>(completion->payload);
    CHECK(result.next_due == passed_on + (partial ? 1 : period));
    CHECK(result.log.size() == (empty ? 0U : 2U));
    for (const auto& entry : result.log) {
        CHECK(entry.date == passed_on);
    }

    (void)simulation.tick();  // N+1: apply the domain command and 193, then recognize a possible race.
    CHECK(simulation.world().today() == passed_on + 1);
    CHECK(simulation.last_report().internal_commands.rejected == (kill_target ? 1U : 0U));
    CHECK(simulation.last_report().internal_commands.applied == (empty ? 1U : 2U));
    const auto& meta = simulation.world().ai().meta;
    CHECK(meta.passes == 1);
    CHECK(meta.partial_passes == (partial ? 1U : 0U));
    CHECK(meta.emit_rejected == 0);
    CHECK(meta.race_rejected == 0);
    const auto* row = simulation.world().find_ai_agent(DynastyId(0));
    REQUIRE(row);
    CHECK(row->last_pass == passed_on);
    CHECK(row->last_command == (empty ? kNoDate : passed_on));
    CHECK(row->due == passed_on + (partial ? 1 : period));
    CHECK((simulation.world().find_ai_frame(DynastyId(0)) != nullptr) == partial);
    const auto committed = simulation.world().ai_log_of(DynastyId(0));
    CHECK(committed.size() == (empty ? 0U : 2U));
    for (const auto& entry : committed) {
        CHECK(entry.date == passed_on);
    }
    const auto accepted_completion =
        std::ranges::count_if(simulation.command_log().entries(), [](const LoggedCommand& entry) {
            return type_of(entry.command) == CommandType::AgentDeliberated && entry.accepted();
        });
    CHECK(accepted_completion == 1);
    pat::test::require_valid(simulation.world());

    if (kill_target) {
        REQUIRE(simulation.pending_internal().size() == 1);
        const auto rejected = std::get<cmd::AgentCommandRejected>(simulation.pending_internal()[0].payload);
        CHECK(rejected.goal == static_cast<std::uint8_t>(ai::GoalKind::SecureLine));
        CHECK(rejected.object == ai::object_key(ai::ObjKind::Person, 3));
        (void)simulation.tick();  // N+2: 194 commits the race recognized on N+1.
        CHECK(simulation.world().today() == passed_on + 2);
        CHECK(simulation.last_report().internal_commands.applied == 1);
        CHECK(simulation.last_report().internal_commands.rejected == 0);
        CHECK(simulation.world().ai().meta.passes == 1);
        CHECK(simulation.world().ai().meta.emit_rejected == 0);
        CHECK(simulation.world().ai().meta.race_rejected == 1);
        const auto journal = simulation.world().ai_log_of(DynastyId(0));
        REQUIRE(journal.size() == 3);
        CHECK(journal.back().reason == 8);
        CHECK(journal.back().date == passed_on + 1);
        CHECK(journal.back().object == ai::object_key(ai::ObjKind::Person, 3));
        CHECK_FALSE(
            simulation.world().find_ai_cooldown(DynastyId(0), ai::GoalKind::SecureLine, rejected.object));
        CHECK(simulation.pending_internal().empty());
        pat::test::require_valid(simulation.world());
    } else {
        CHECK(simulation.pending_internal().empty());
    }
}

TEST_CASE("ai framework: completion clears a commitment lost on its apply boundary") {
    Fixture f;
    f.enable();
    const DynastyId house(0);
    const DynastyId other(1);
    const CharacterId person(3);
    const auto key = ai::object_key(ai::ObjKind::Person, person.value());
    const auto live = ai::object_key(ai::ObjKind::Person, 4);
    const auto day = f.world.today();
    const auto goal = ai::GoalKind::SecureLine;
    auto agent = *f.world.find_ai_agent(house);
    agent.commit_goal = static_cast<std::uint8_t>(goal);
    agent.commit_object = key;
    agent.commit_since = day;
    agent.commit_utility = 720;
    REQUIRE(f.world.set_ai_agent(agent));
    ai::Goal current;
    current.dynasty = house;
    current.goal = goal;
    current.flags = ai::kGoalCurrent | ai::kGoalCommitted;
    current.held_since = day;
    current.utility = agent.commit_utility;
    REQUIRE(f.world.set_ai_goal(current));

    cmd::AgentDeliberated receipt;
    receipt.dynasty = house;
    receipt.ap = agent.ap;
    receipt.ap_month = agent.ap_month;
    receipt.next_due = day + 7;
    receipt.commit_goal = agent.commit_goal;
    receipt.commit_object = key;
    receipt.commit_since = day;
    receipt.commit_utility = agent.commit_utility;
    receipt.goals.push_back(current);
    receipt.cooldowns = {{house, goal, key, day + 20}, {house, goal, live, day + 21}};
    ai::LogEntry entry;
    entry.date = day;
    entry.goal = agent.commit_goal;
    entry.outcome = ai::Outcome::Held;
    entry.object = key;
    receipt.log.push_back(entry);
    REQUIRE(validate(f.world, Command{{}, receipt}, f.content()).has_value());
    const auto passes = f.world.ai().meta.passes;
    const auto neighbour = *f.world.find_ai_agent(other);

    SUBCASE("a deferred choice must also drop its best candidate") {
        receipt.outcome = cmd::AgentPassOutcome::Partial;
        receipt.frame.started = day;
        receipt.frame.goals[0] = agent.commit_goal;
        receipt.frame.best_key = key;
        receipt.frame.best_score = 500;
    }
    SUBCASE("no orders were issued in this complete pass") {
        REQUIRE(receipt.issued == 0);
    }
    (void)f.world.advance_day();
    REQUIRE(f.world.die(person, CauseOfDeath::Illness));
    REQUIRE(f.world.find_ai_agent(house)->commit_object == 0);

    const Command command{{}, receipt};
    CommandLog log;
    const auto stats = process_commands(
        f.world, std::span<const Command>(&command, 1), CommandSource::Internal, log, f.content());
    REQUIRE(stats.applied == 1);
    CHECK(stats.rejected == 0);
    CHECK(f.world.ai().meta.passes == passes + 1);
    const auto& accepted = *f.world.find_ai_agent(house);
    CHECK(accepted.last_pass == day);
    CHECK(accepted.last_command == agent.last_command);
    CHECK(accepted.due == receipt.next_due);
    CHECK(accepted.commit_goal == 0);
    CHECK(accepted.commit_object == 0);
    CHECK(accepted.commit_since == kNoDate);
    CHECK(accepted.commit_utility == 0);
    const auto* retained = f.world.find_ai_goal(house, goal);
    REQUIRE(retained != nullptr);
    CHECK(retained->flags == ai::kGoalCurrent);
    CHECK(*f.world.find_ai_agent(other) == neighbour);
    CHECK_FALSE(f.world.find_ai_cooldown(house, goal, key));
    CHECK(f.world.find_ai_cooldown(house, goal, live) != nullptr);
    if (receipt.outcome == cmd::AgentPassOutcome::Partial) {
        const auto* frame = f.world.find_ai_frame(house);
        REQUIRE(frame != nullptr);
        CHECK(frame->best_key == 0);
        CHECK(frame->best_score == 0);
    }
    const auto journal = f.world.ai_log_of(house);
    REQUIRE(journal.size() == 1);
    CHECK(journal.front().object == key);
    CHECK(journal.front().date == day);
    pat::test::require_valid(f.world);

    auto invalid = receipt;
    invalid.commit_object = ai::object_key(ai::ObjKind::Person, 999'999);
    CHECK_FALSE(validate(f.world, Command{{}, invalid}, f.content()).has_value());
    invalid = receipt;
    invalid.commit_since = day + 2;
    CHECK_FALSE(validate(f.world, Command{{}, invalid}, f.content()).has_value());
    (void)f.world.advance_day();
    (void)f.world.advance_day();
    receipt.log.front().date = f.world.today() - 1;
    receipt.cooldowns.clear();
    receipt.frame = {};
    receipt.outcome = cmd::AgentPassOutcome::Complete;
    CHECK_FALSE(validate(f.world, Command{{}, receipt}, f.content()).has_value());
}

TEST_CASE("ai framework: AI-A4 hidden foreign state does not change stub decisions") {
    Fixture f;
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(DynastyId(2)), 100));
    crisis::Plot hidden;
    hidden.organizer = DynastyId(2);
    hidden.organizer_char = CharacterId(2);
    hidden.candidate = CharacterId(1);
    hidden.target = CharacterId(0);
    hidden.created = f.world.today();
    hidden.secrecy_x100 = 6700;
    const auto plot_id = f.world.add_crisis_plot(hidden);
    REQUIRE(plot_id.has_value());
    f.enable();
    Fixture g = f;
    REQUIRE(g.world.post_money(economy::AccountRef::of(DynastyId(2)), economy::LedgerCode::TaxNobility, 1) ==
            1);
    crisis::Suspicion suspicion;
    suspicion.dynasty = DynastyId(2);
    suspicion.value_x100 = 7000;
    suspicion.since = g.world.today();
    REQUIRE(g.world.set_crisis_suspicion(suspicion));
    crisis::StanceRow stance;
    stance.dynasty = DynastyId(2);
    stance.stance = crisis::Stance::Plotter;
    stance.loyalty_x100 = -7000;
    stance.since = g.world.today();
    REQUIRE(g.world.set_crisis_stance(stance));
    g.world.set_character_loyalty_head(CharacterId(2), Fixed32::from_int(-50));
    auto plot = *g.world.find_crisis_plot(*plot_id);
    plot.secrecy_x100 = 1200;
    REQUIRE(g.world.update_crisis_plot(plot));
    auto member = g.world.crisis_plot_members(*plot_id).front();
    member.contrib[0] = 15;
    REQUIRE(g.world.update_crisis_plot_member(member));
    REQUIRE(g.world.add_opinion(CharacterId(1), CharacterId(2), Fixed32::from_int(-50), 1));
    ai::AiView view(g.world, DynastyId(0), g.rules);
    CHECK_FALSE(view.plot(*plot_id).has_value());
    ai::AiView own(g.world, DynastyId(2), g.rules);
    REQUIRE(own.plot(*plot_id).has_value());
    CHECK(own.plot(*plot_id)->secrecy.has_value());
    REQUIRE(view.house(DynastyId(2)).has_value());
    CHECK_FALSE(view.house(DynastyId(2))->treasury.has_value());
    CHECK_FALSE(view.house(DynastyId(2))->loyalty.has_value());
    CHECK_FALSE(view.person(CharacterId(2))->loyalty_head.has_value());
    CHECK(view.house(DynastyId(0))->treasury.has_value());
    CHECK(view.person(CharacterId(0))->skills.has_value());
    CHECK_FALSE(view.person(CharacterId(2))->skills.has_value());
    CHECK_FALSE(view.opinion(CharacterId(1), CharacterId(2)).has_value());
    const std::array selected{DynastyId(0)};
    ExampleAgent a;
    ExampleAgent b;
    CHECK(run(f, a, selected) == run(g, b, selected));
    CHECK(f.world.compute_hash() != g.world.compute_hash());
    plot.exposure_x100 = 3000;
    REQUIRE(g.world.update_crisis_plot(plot));
    const auto revealed = view.plot(*plot_id);
    REQUIRE(revealed.has_value());
    CHECK_FALSE(revealed->secrecy.has_value());
    CHECK_FALSE(revealed->contributions.has_value());
    CHECK(revealed->members.size() == 1);
}

TEST_CASE("ai framework: configuration guards difficulty lock reset and disabled hash") {
    Fixture f;
    const auto disabled_hash = f.world.compute_hash();
    pat::test::start_game(f.world, DynastyId(0));
    f.execute({{}, cmd::SetAiOptions{1, ai::Difficulty::Realistic, ai::kAllowPlayerAutopilot}});
    const Command normal{{}, cmd::ConfigureAgent{DynastyId(0)}};
    CHECK_FALSE(validate(f.world, normal, f.content()).has_value());
    const Command autopilot{
        {}, cmd::ConfigureAgent{DynastyId(0), ai::AgentKind::Dynasty, HouseAiMode::Autopilot}};
    f.execute(autopilot);
    CHECK(is_ai_managed(f.world, DynastyId(0)));
    auto content = f.content();
    content.developer_mode = true;
    Command dev{DynastyId{}, cmd::ConfigureAgent{DynastyId(1)}};
    REQUIRE(validate(f.world, dev, content).has_value());
    apply(f.world, dev, content);
    CHECK_FALSE(validate(f.world, Command{DynastyId(1), cmd::SetAiOptions{}}, content).has_value());
    Simulation simulation(f.world);
    simulation.tick();
    const Command difficulty{{}, cmd::SetAiOptions{1, ai::Difficulty::Ruthless, ai::kAllowPlayerAutopilot}};
    CHECK_FALSE(validate(simulation.world(), difficulty, f.content()).has_value());
    CHECK(validate(simulation.world(), difficulty, content).has_value());
    f.execute({{},
               cmd::ConfigureAgent{DynastyId(1),
                                   ai::AgentKind::Dynasty,
                                   HouseAiMode::Agent,
                                   1,
                                   ai::Archetype::Ambitious,
                                   cmd::kRemoveAgent}});
    CHECK_FALSE(f.world.find_ai_agent(DynastyId(1)));
    Fixture pristine;
    pristine.enable();
    pristine.execute({{}, cmd::SetAiOptions{0}});
    CHECK(pristine.world.compute_hash() == disabled_hash);
    CHECK(pristine.world.ai().agents.empty());
}

TEST_CASE("ai framework: tags 192 through 197 roundtrip and truncation") {
    Fixture f;
    f.enable();
    cmd::AgentDeliberated pass;
    pass.dynasty = DynastyId(0);
    pass.next_due = f.world.today() + 7;
    pass.ap_month = f.world.today();
    pass.ap = 4;
    pass.wu = 50;
    pass.issued = 1;
    ai::LogEntry entry;
    entry.dynasty = pass.dynasty;
    entry.date = f.world.today();
    entry.reason = 1;
    entry.top[0] = {19000, 50};
    pass.log.push_back(entry);
    std::vector<Command> commands{
        {{}, cmd::ConfigureAgent{DynastyId(0)}},
        {{}, pass},
        {{}, cmd::AgentCommandRejected{DynastyId(0), 12, 1, ai::object_key(ai::ObjKind::Person, 0), 2}},
        {{}, cmd::SetAgentTier{DynastyId(0), 1}},
        {{}, cmd::SetAiOptions{}},
        {{}, cmd::AdjustAgentGoal{DynastyId(0), 2, -500, f.world.today() + 180}}};
    auto partial = pass;
    partial.outcome = cmd::AgentPassOutcome::Partial;
    partial.frame.dynasty = pass.dynasty;
    partial.frame.started = f.world.today();
    partial.frame.goals[0] = 2;
    partial.frame.pass_seed = 0x1234567812345678ULL;
    partial.frame.cursor = ai::object_key(ai::ObjKind::Person, 2);
    commands.push_back({{}, partial});
    for (const Command& command : commands) {
        CAPTURE(to_string(type_of(command)));
        pat::core::ByteWriter out;
        write_command(out, command);
        pat::core::ByteReader in(out.data());
        Command decoded;
        REQUIRE(read_command(in, decoded));
        CHECK(in.at_end());
        CHECK(command == decoded);
        for (std::size_t end = 0; end < out.size(); ++end) {
            pat::core::ByteReader truncated(std::span<const std::uint8_t>(out.data()).first(end));
            CHECK_FALSE(read_command(truncated, decoded));
        }
    }
    Replay replay;
    replay.start = f.world.today();
    replay.total_ticks = 1;
    CommandLog journal;
    for (const Command& command : commands) {
        replay.commands.push_back({f.world.today() + 1, command});
        journal.append({f.world.today() + 1, CommandSource::External, Rejection::None, command});
    }
    const auto decoded_replay = deserialize_replay(serialize_replay(replay));
    REQUIRE(decoded_replay.has_value());
    CHECK(decoded_replay.value() == replay);
    const auto decoded_journal = CommandLog::deserialize(journal.serialize());
    REQUIRE(decoded_journal.has_value());
    CHECK(decoded_journal.value() == journal);
    const auto before = f.world.compute_hash();
    auto invalid = pass;
    invalid.log.push_back(entry);
    invalid.log.back().outcome = static_cast<ai::Outcome>(255);
    CHECK_FALSE(validate(f.world, Command{{}, invalid}, f.content()).has_value());
    CHECK(f.world.compute_hash() == before);
    // Standalone command shape checks; real boundary timing is covered by the installed test system.
    f.execute({{}, pass});
    const Date rejected_on = f.world.today();
    (void)f.world.advance_day();
    f.execute(commands[2]);
    CHECK(f.world.ai().meta.race_rejected == 1);
    const auto* cooldown = f.world.find_ai_cooldown(
        DynastyId(0), ai::GoalKind::SecureLine, ai::object_key(ai::ObjKind::Person, 0));
    REQUIRE(cooldown);
    CHECK(cooldown->until == rejected_on + f.rules.cooldowns.race_days);
    CHECK(f.world.ai_log_of(DynastyId(0)).back().date == rejected_on);
    pat::test::require_valid(f.world);
}

TEST_CASE("ai framework: planners cannot include mutable hosts or accept mutable World") {
    const auto root = std::filesystem::path(PATRIARCH_SOURCE_DIR) / "src/sim/ai/planners";
    if (!std::filesystem::exists(root)) {
        return;
    }
    const std::regex mutable_world(R"((^|[^a-zA-Z_])World\s*&(?!\s*const))");
    for (const auto& file : std::filesystem::recursive_directory_iterator(root)) {
        if (!file.is_regular_file() ||
            (file.path().extension() != ".cpp" && file.path().extension() != ".hpp")) {
            continue;
        }
        CAPTURE(file.path().string());
        std::ifstream input(file.path());
        const std::string source((std::istreambuf_iterator<char>(input)), {});
        CHECK(source.find("pat/sim/world.hpp") == std::string::npos);
        CHECK(source.find("pat/sim/simulation.hpp") == std::string::npos);
        CHECK(source.find("pat/sim/system.hpp") == std::string::npos);
        CHECK_FALSE(std::regex_search(source, mutable_world));
    }
}

TEST_CASE("ai framework: domain projections disclose public facts and only own exact data") {
    Fixture f;
    auto columns = f.world.economy_columns_mut();
    columns.unrest[0] = Fixed32::from_int(35);
    columns.unrest[1] = Fixed32::from_int(35);
    columns.control[0] = Fixed32::from_int(70);
    columns.control[1] = Fixed32::from_int(70);
    ai::AiView view(f.world, DynastyId(0), f.rules);
    REQUIRE(view.house(DynastyId(1)).has_value());
    CHECK(view.house(DynastyId(1))->head == CharacterId(1));
    CHECK(view.house(DynastyId(1))->rank >= 0);
    CHECK(view.person(CharacterId(1))->born == Date::from_ymd(1670, 1, 1));
    CHECK(view.person(CharacterId(0))->health.has_value());
    CHECK_FALSE(view.person(CharacterId(1))->health.has_value());
    const auto provinces = view.provinces();
    REQUIRE(provinces.size() == 3);
    CHECK(provinces[1].owner == DynastyId(1));
    CHECK(provinces[1].unrest_band == 1);
    CHECK(provinces[0].unrest == Fixed32::from_int(35));
    CHECK(provinces[0].control.has_value());
    CHECK_FALSE(provinces[1].unrest.has_value());
    CHECK_FALSE(provinces[1].control.has_value());
    CHECK(provinces[0].mood.has_value());
    CHECK_FALSE(provinces[1].mood.has_value());
    REQUIRE(view.finances(DynastyId(0)).has_value());
    CHECK(view.finances(DynastyId(0))->open_lines.size() == economy::kLedgerLineCount);
    CHECK_FALSE(view.finances(DynastyId(1)).has_value());

    court::Office office;
    office.type = 1;
    office.holder = CharacterId(1);
    office.since = f.world.today();
    REQUIRE(f.world.add_court_office(office).has_value());
    court::Vacancy vacancy;
    vacancy.type = 2;
    vacancy.opened = f.world.today();
    vacancy.decide_by = f.world.today() + 30;
    const auto vacancy_id = f.world.add_court_vacancy(vacancy);
    REQUIRE(vacancy_id.has_value());
    court::Petition petition;
    petition.vacancy = *vacancy_id;
    petition.petitioner = DynastyId(1);
    petition.candidate = CharacterId(1);
    petition.submitted = f.world.today();
    petition.gift_kop = 123456;
    REQUIRE(f.world.add_court_petition(petition).has_value());
    REQUIRE(view.offices().size() == 1);
    CHECK(view.offices()[0].holder == CharacterId(1));
    CHECK_FALSE(view.offices()[0].own_details.has_value());
    CHECK(view.vacancies().size() == 1);
    REQUIRE(view.petitions().size() == 1);
    CHECK(view.petitions()[0].candidate == CharacterId(1));
    CHECK_FALSE(view.petitions()[0].own_details.has_value());
    ai::AiView other(f.world, DynastyId(1), f.rules);
    REQUIRE(other.petitions()[0].own_details.has_value());
    CHECK(other.petitions()[0].own_details->gift_kop == 123456);

    crisis::Claim claim;
    claim.claimant = CharacterId(1);
    claim.house = DynastyId(1);
    claim.pressed = f.world.today();
    REQUIRE(f.world.set_crisis_claim(claim));
    REQUIRE(f.world.set_crisis_claim_support({DynastyId(2), CharacterId(1), f.world.today()}));
    REQUIRE(view.realm().has_value());
    CHECK(view.realm()->emperor == CharacterId(0));
    CHECK(view.claims() == f.world.crisis().claims);
    CHECK(view.claim_support() == f.world.crisis().support);
    REQUIRE(f.world.enable_diplomacy(0));
    diplomacy::TreatyRow treaty;
    treaty.a = DynastyId(1);
    treaty.b = DynastyId(2);
    treaty.start = f.world.today();
    treaty.end = f.world.today() + 365;
    REQUIRE(f.world.add_treaty(treaty).has_value());
    CHECK(view.treaties().size() == 1);

    events::Instance event;
    event.event_key = 123;
    event.scope = events::Scope::make(events::ScopeKind::Dynasty, 0);
    event.recipient = DynastyId(0);
    event.fired_on = f.world.today();
    event.avail_mask = 1;
    REQUIRE(f.world.enqueue_event_instance(event).has_value());
    event.recipient = DynastyId(1);
    event.event_key = 124;
    REQUIRE(f.world.enqueue_event_instance(event).has_value());
    REQUIRE(view.event_queue().size() == 1);
    CHECK(view.event_queue()[0].recipient == DynastyId(0));

    REQUIRE(f.world.enable_army(ProvinceId(0)));
    army::Army troop;
    troop.owner_kind = army::OwnerKind::Dynasty;
    troop.owner = DynastyId(0);
    troop.tag = army::ArmyTag::Regular;
    troop.pos_kind = army::PosKind::InProvince;
    troop.province = ProvinceId(0);
    troop.home = ProvinceId(0);
    troop.comp = {1000, 0, 0, 0};
    troop.raised_on = f.world.today();
    REQUIRE(f.world.create_army(troop).has_value());
    troop.owner = DynastyId(1);
    troop.province = ProvinceId(1);
    troop.home = ProvinceId(1);
    REQUIRE(f.world.create_army(troop).has_value());
    REQUIRE(view.armies().size() == 1);
    CHECK(view.armies()[0].owner == DynastyId(0));
    const auto graph =
        army::ProvinceGraph::build({{StringId(101), 20, 0}, {StringId(100), 0, 0}, {StringId(102), 40, 0}},
                                   {{0, 1, 20, army::Road::None}});
    REQUIRE(graph.has_value());
    ai::AiView adjacent(f.world, DynastyId(0), f.rules, nullptr, &graph.value());
    REQUIRE(adjacent.armies().size() == 2);
    // Definition IDs, rather than equal World/node indices, bind the graph to the view.
    troop.owner = DynastyId(2);
    troop.province = ProvinceId(2);
    troop.home = ProvinceId(2);
    REQUIRE(f.world.create_army(troop).has_value());
    CHECK(adjacent.armies().size() == 2);
    pat::test::require_valid(f.world);
}
