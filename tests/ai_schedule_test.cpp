#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/crisis/phase.hpp"
#include "pat/sim/crisis_rules.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"
#include "pat/sim/traits.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <memory>

#include "ai_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::sim;
using pat::core::Fixed32;
using pat::test::dynasty_ai::Fixture;
namespace runtime = pat::sim::ai::runtime;

enum class Plan { Idle, Search, Heir, TryExpensive };

/// Four scored candidates and one shared validation. All progress lives in the persisted frame.
struct Planner final : runtime::Agent {
    Plan plan;
    CharacterId heir;
    explicit Planner(Plan choice, CharacterId successor) : plan(choice), heir(successor) {}
    ai::AgentKind kind() const override { return ai::AgentKind::Dynasty; }
    void perceive(runtime::PassContext&, runtime::Knowledge&) override {}
    void
    deliberate(runtime::PassContext& context, const runtime::Knowledge&, runtime::GoalSet& goals) override {
        ai::Goal first;
        const auto agent = context.view.agent();
        REQUIRE(agent.has_value());
        first.goal = agent->last_pass == kNoDate ? ai::GoalKind::SecureLine : ai::GoalKind::GrowWealth;
        goals.push_back(first);
    }
    runtime::StepResult
    act(runtime::PassContext& context, const runtime::GoalSet& goals, runtime::PlanFrame& frame) override {
        if (plan == Plan::Idle) {
            return runtime::StepResult::Nothing;
        }
        if (plan == Plan::TryExpensive) {
            CHECK(context.out.emit(cmd::StartPlot{}) == runtime::EmitResult::NoAp);
            CHECK(context.out.spent() == 0);
            return runtime::StepResult::Done;
        }
        if (plan == Plan::Heir) {
            CHECK(context.tier == 1);
            CHECK(context.out.emit(cmd::SetHeir{heir, {}}) == runtime::EmitResult::Issued);
            return runtime::StepResult::Done;
        }
        REQUIRE(!goals.empty());
        if (frame.step != 0) {
            CHECK(goals.front().goal == ai::GoalKind::SecureLine);
        }
        CHECK(frame.pass_seed == context.pass_seed);
        frame.planner = ai::PlannerId::Dynasty;
        const auto limit = context.candidate_limit(4);
        for (auto index = frame.step; index < limit; ++index) {
            if (!context.wu.try_spend(static_cast<std::uint64_t>(context.rules.budget.marriage_wu))) {
                return runtime::StepResult::NeedMoreBudget;
            }
            const auto key = ai::object_key(ai::ObjKind::Person, index);
            const auto score = static_cast<std::int32_t>((context.pass_seed + index) % 17);
            if (frame.best_key == 0 || score > frame.best_score) {
                frame.best_key = key;
                frame.best_score = score;
            }
            frame.cursor = key;
            ++frame.step;
        }
        const auto result =
            context.out.emit(cmd::SetEducation{CharacterId(3 + context.view.viewer().value()),
                                               static_cast<std::uint8_t>(1 + ai::object_id(frame.best_key)),
                                               {}},
                             frame.goals[0],
                             frame.best_key);
        if (result == runtime::EmitResult::NeedMoreBudget) {
            return runtime::StepResult::NeedMoreBudget;
        }
        CHECK(result == runtime::EmitResult::Issued);
        return runtime::StepResult::Done;
    }
    void explain(runtime::PassContext&, const runtime::PlanFrame&) const override {}
};

void install(Simulation& simulation,
             const ai::AiRules& rules,
             Plan plan,
             CharacterId heir = {},
             std::shared_ptr<ai::ScheduleCounters> counters = {}) {
    runtime::AgentRegistry registry;
    REQUIRE(registry.add(std::make_unique<Planner>(plan, heir)));
    ai::install_ai_systems(
        simulation, std::make_shared<const ai::AiRules>(rules), std::move(registry), std::move(counters));
}

void schedule(Fixture& f, DynastyId id, std::uint8_t tier, int delay) {
    auto row = *f.world.find_ai_agent(id);
    row.tier = tier;
    row.base_tier = tier;
    row.due = f.world.today() + delay;
    REQUIRE(f.world.set_ai_agent(row));
}

TEST_CASE("ai schedule: delayed search survives a save with one random draw and the same decision") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(1), 2, 60);
    Simulation fast(f.world);
    install(fast, f.rules, Plan::Search);
    (void)fast.tick();
    REQUIRE(fast.pending_internal().size() == 2);
    const auto expected = fast.pending_internal().front();
    REQUIRE(type_of(expected) == CommandType::SetEducation);
    auto rng = f.world.rng();
    const auto seed = rng.stream("ai.agent", 0).next_u64();
    CHECK(fast.world().rng().save() == rng.save());

    f.rules.budget.quota_wu = 225;
    f.rules.budget.carry_pm = 0;
    Simulation slow(f.world);
    install(slow, f.rules, Plan::Search);
    for (int day = 1; day <= 2; ++day) {
        (void)slow.tick();
        REQUIRE(slow.pending_internal().size() == 1);
        const auto& pass = std::get<cmd::AgentDeliberated>(slow.pending_internal().front().payload);
        CHECK(pass.outcome == cmd::AgentPassOutcome::Partial);
        CHECK(pass.frame.pass_seed == seed);
        CHECK(pass.frame.step == day);
        CHECK(pass.wu == 220);
        CHECK(pass.frame.wu_spent == static_cast<std::uint32_t>(day * 220));
        CHECK(pass.frame.goals[0] == static_cast<std::uint8_t>(ai::GoalKind::SecureLine));
        CHECK(slow.world().rng().save() == rng.save());
    }
    REQUIRE(slow.world().find_ai_frame(DynastyId(0)));
    auto decoded = deserialize_save(serialize_save(slow.world(), slow.pending_internal()));
    REQUIRE(decoded.has_value());
    Simulation loaded(f.world);
    install(loaded, f.rules, Plan::Search);
    loaded.restore_state(std::move(decoded.value().world), std::move(decoded.value().pending_internal));
    for (int day = 3; day <= 6; ++day) {
        (void)slow.tick();
        (void)loaded.tick();
        REQUIRE(loaded.last_report().internal_commands.rejected == 0);
        CHECK(loaded.world().compute_hash() == slow.world().compute_hash());
        CHECK(std::ranges::equal(loaded.pending_internal(), slow.pending_internal()));
        CHECK(loaded.world().rng().save() == rng.save());
        if (day == 5) {
            REQUIRE(loaded.pending_internal().size() == 2);
            CHECK(loaded.pending_internal().front() == expected);
            const auto& pass = std::get<cmd::AgentDeliberated>(loaded.pending_internal().back().payload);
            CHECK(pass.outcome == cmd::AgentPassOutcome::Complete);
            CHECK(pass.issued == 1);
            CHECK(pass.wu == 202);
            CHECK(pass.ap == 5);
        }
    }
    CHECK(loaded.world().ai().meta.partial_passes == 4);
    CHECK(loaded.world().ai().meta.passes == 5);
    CHECK_FALSE(loaded.world().find_ai_frame(DynastyId(0)));
    CHECK(ai::check_ai_invariants(loaded.world(), f.rules).empty());
    pat::test::require_valid(loaded.world());
}

TEST_CASE("ai schedule: carried work is bounded and cannot starve the prior frame") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(0), 1, 2);
    schedule(f, DynastyId(1), 2, 1);
    f.rules.budget.quota_wu = 225;
    Simulation sim(f.world);
    install(sim, f.rules, Plan::Search);
    (void)sim.tick();
    REQUIRE(sim.pending_internal().size() == 1);
    CHECK(sim.world().ai().meta.wu_carry == 5);
    (void)sim.tick();
    REQUIRE(sim.pending_internal().size() == 1);
    const auto& resumed = std::get<cmd::AgentDeliberated>(sim.pending_internal().front().payload);
    CHECK(resumed.dynasty == DynastyId(1));
    CHECK(resumed.frame.step == 2);
    CHECK(resumed.frame.cursor == ai::object_key(ai::ObjKind::Person, 1));
    CHECK(sim.world().ai().meta.wu_carry == 10);
    (void)sim.tick();
    REQUIRE(sim.pending_internal().size() == 2);
    CHECK(sim.pending_internal().front().actor == DynastyId(1));
    (void)sim.tick();
    REQUIRE(!sim.pending_internal().empty());
    CHECK(std::get<cmd::AgentDeliberated>(sim.pending_internal().front().payload).dynasty == DynastyId(0));
}

TEST_CASE("ai schedule: attention uses the house size and skills, elapsed months and real spending") {
    Fixture f;
    f.enable();
    const auto house = DynastyId(0);
    for (int i = 0; i < 10; ++i) {
        CharacterInit member;
        member.dynasty = house;
        member.birth_date = Date::from_ymd(1680, 5, 23);
        REQUIRE(f.world.create_character(member).valid());
    }
    REQUIRE(f.world.members_of(house).size() == 12);
    f.world.set_character_skill(CharacterId(0), Skill::Diplomacy, Fixed32::from_int(8));
    f.world.set_character_skill(CharacterId(0), Skill::Stewardship, Fixed32::from_int(10));
    auto row = *f.world.find_ai_agent(house);
    const auto first = ai::pass_attention(f.world, row, f.rules);
    CHECK(first.month == f.world.today());
    CHECK(first.stock == 11);
    CHECK(first.allowance == 5);
    row.ap_month = first.month;
    row.ap = 8;
    const auto same_pass = ai::pass_attention(f.world, row, f.rules, 3);
    CHECK(same_pass.stock == 8);
    CHECK(same_pass.allowance == 2);
    row.ap = 2;
    CHECK(ai::pass_attention(f.world, row, f.rules).allowance == 2);
    row.ap_month = Date::from_ymd(1702, 12, 1);
    CHECK(ai::pass_attention(f.world, row, f.rules).stock == 13);
    row.ap_month = Date::from_ymd(1702, 5, 1);
    CHECK(ai::pass_attention(f.world, row, f.rules).stock == 22);
    row.ap_month = kNoDate;
    row.ap = 0;
    REQUIRE(f.world.set_ai_options(ai::Difficulty::Friendly, 0));
    CHECK(ai::pass_attention(f.world, row, f.rules).stock == 8);
    REQUIRE(f.world.set_ai_options(ai::Difficulty::Ruthless, 0));
    CHECK(ai::pass_attention(f.world, row, f.rules).stock == 13);
}

TEST_CASE("ai schedule: receipts split paid work once and saturate the existing narrow field") {
    Fixture f;
    WorkBudget budget;
    budget.reset(100000);
    REQUIRE(budget.try_spend(1500));  // earlier house
    const auto start = budget.used();
    REQUIRE(budget.try_spend(190));
    ai::runtime::DecisionLogWriter log(budget, f.rules.budget, start);
    REQUIRE(log.append({}));
    REQUIRE(budget.try_spend(10));
    REQUIRE(log.append({}));
    const auto fee = static_cast<std::uint64_t>(f.rules.budget.log_wu);
    CHECK(log.entries()[0].wu == 190 + fee);
    CHECK(log.entries()[1].wu == 10 + fee);
    CHECK(static_cast<std::uint64_t>(log.entries()[0].wu) + log.entries()[1].wu == budget.used() - start);
    REQUIRE(budget.try_spend(80000));
    REQUIRE(log.append({}));
    CHECK(log.entries()[2].wu == 65535);
    CHECK_FALSE(budget.over_budget());
}

TEST_CASE("ai schedule: affordable issues only and a single day of unused work") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(0), 1, 3);
    schedule(f, DynastyId(1), 2, 100);
    Simulation simulation(f.world);
    install(simulation, f.rules, Plan::TryExpensive);
    for (int day = 0; day < 2; ++day) {
        (void)simulation.tick();
        CHECK(simulation.pending_internal().empty());
        CHECK(simulation.world().ai().meta.wu_carry == 6000);
        CHECK(simulation.world().rng().save() == f.world.rng().save());
    }
    (void)simulation.tick();
    REQUIRE(simulation.pending_internal().size() == 1);
    const auto& pass = std::get<cmd::AgentDeliberated>(simulation.pending_internal().front().payload);
    CHECK(pass.issued == 0);
    CHECK(pass.ap == 6);
    CHECK(pass.wu == 202);
    CHECK(pass.next_due == simulation.world().today() + 7);
    REQUIRE(pass.log.size() == 1);
    CHECK(pass.log.front().wu == pass.wu);
    CHECK(pass.log.front().reason == 2);
    CHECK(pass.log.front().outcome == ai::Outcome::Skipped);
    CHECK(simulation.world().ai().meta.wu_carry == 6000);
    (void)simulation.tick();
    REQUIRE(simulation.last_report().internal_commands.rejected == 0);
    CHECK(simulation.world().ai().meta.emit_rejected == 0);
}

TEST_CASE("ai schedule: the death of a distant head brings the succession decision forward") {
    Fixture f;
    f.enable();
    const DynastyId house(1);
    schedule(f, DynastyId(0), 1, 100);
    schedule(f, house, 3, 70);
    f.world.set_dynasty_succession_law(house, SuccessionLaw::Appointment);
    CharacterInit son;
    son.dynasty = house;
    son.father = CharacterId(1);
    son.birth_date = Date::from_ymd(1687, 1, 1);
    son.sex = Sex::Male;
    const auto successor = f.world.create_character(son);
    REQUIRE(successor.valid());
    son.birth_date = Date::from_ymd(1690, 1, 1);
    const auto choice = f.world.create_character(son);
    REQUIRE(choice.valid());

    Simulation simulation(f.world);
    f.rules.schedule.promotion_days = 4;
    install(simulation, f.rules, Plan::Heir, choice);
    simulation.restore_state(f.world, {{{}, cmd::Die{CharacterId(1), CauseOfDeath::Illness}}});
    (void)simulation.tick();
    REQUIRE(simulation.last_report().internal_commands.rejected == 0);
    REQUIRE(simulation.world().dynasties().head[house.value()] == successor);
    const auto raised = simulation.world().today();
    const auto orders = simulation.pending_internal();
    REQUIRE(orders.size() == 3);
    REQUIRE(type_of(orders.front()) == CommandType::SetAgentTier);
    const auto& tier = std::get<cmd::SetAgentTier>(orders.front().payload);
    CHECK(tier.tier == 1);
    CHECK(tier.until == raised + 4);
    CHECK(tier.reason == 15);
    CHECK(type_of(orders[1]) == CommandType::SetHeir);
    CHECK(orders[1].actor == house);
    (void)simulation.tick();
    REQUIRE(simulation.last_report().internal_commands.rejected == 0);
    const auto* active = simulation.world().find_ai_agent(house);
    REQUIRE(active);
    CHECK(active->tier == 1);
    CHECK(active->due == raised + 7);
    CHECK(active->last_command == raised);
    CHECK(active->ap == 4);
    for (int i = 0; i < 3; ++i) {
        (void)simulation.tick();
    }
    REQUIRE(simulation.last_report().internal_commands.rejected == 0);
    const auto* restored = simulation.world().find_ai_agent(house);
    REQUIRE(restored);
    CHECK(restored->tier == 3);
    CHECK(restored->tier_until == kNoDate);
    CHECK(restored->due == raised + 7);
    CHECK(simulation.world().ai().meta.passes == 1);
}

TEST_CASE("ai schedule: an accepted crisis phase interrupts both houses once, including a budget wait") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(0), 2, 20);
    schedule(f, DynastyId(1), 3, 80);
    f.rules.budget.quota_wu = 190;
    Simulation sim(f.world);
    sim.set_crisis_content(std::make_shared<const crisis::CrisisRules>(crisis::CrisisRules::defaults()));
    install(sim, f.rules, Plan::Idle);
    const auto reason = static_cast<std::uint16_t>(crisis::PhaseReason::Event);
    sim.restore_state(f.world, {{{}, cmd::SetCrisisPhase{2, 0, reason}}});
    (void)sim.tick();
    REQUIRE(sim.last_report().internal_commands.rejected == 0);
    REQUIRE(sim.pending_internal().size() == 3);
    CHECK(type_of(sim.pending_internal()[0]) == CommandType::SetAgentTier);
    CHECK(type_of(sim.pending_internal()[1]) == CommandType::SetAgentTier);
    CHECK(std::get<cmd::AgentDeliberated>(sim.pending_internal()[2].payload).dynasty == DynastyId(0));
    (void)sim.tick();
    REQUIRE(sim.last_report().internal_commands.rejected == 0);
    REQUIRE(sim.pending_internal().size() == 1);
    CHECK(std::get<cmd::AgentDeliberated>(sim.pending_internal()[0].payload).dynasty == DynastyId(1));
    (void)sim.tick();
    CHECK(sim.pending_internal().empty());
    CHECK(sim.world().ai().meta.passes == 2);
    CHECK(sim.world().ai().meta.wu_carry == 95);
}

TEST_CASE("ai schedule: head hints must clear the configured lead before replacing the archetype") {
    Fixture f;
    f.enable();
    const DynastyId house(1);
    schedule(f, DynastyId(0), 1, 100);
    schedule(f, house, 3, 70);
    CharacterInit next;
    next.dynasty = house;
    next.birth_date = Date::from_ymd(1671, 1, 1);
    next.traits[0] = 1;
    next.traits[1] = 2;
    const auto leader = f.world.create_character(next);
    REQUIRE(leader.valid());
    for (std::int32_t strength : {99, 100}) {
        auto catalog = std::make_shared<TraitCatalog>();
        for (std::uint16_t i = 1; i <= 2; ++i) {
            TraitDef trait;
            trait.id = i;
            trait.ai_hint.emplace_back("steward", strength);
            catalog->definitions.push_back(std::move(trait));
        }
        SimulationConfig config;
        config.traits = std::move(catalog);
        Simulation sim(f.world, config);
        install(sim, f.rules, Plan::Idle);
        sim.restore_state(f.world, {{{}, cmd::SetDynastyHead{house, leader}}});
        (void)sim.tick();
        REQUIRE(sim.last_report().internal_commands.rejected == 0);
        (void)sim.tick();
        REQUIRE(sim.last_report().internal_commands.rejected == 0);
        const auto* row = sim.world().find_ai_agent(house);
        REQUIRE(row);
        const auto expected = strength == 100 ? ai::Archetype::Steward : ai::Archetype::Ambitious;
        CHECK(row->archetype == expected);
        CHECK(row->base_tier == 3);
        CHECK(row->tier == 1);
    }
}

TEST_CASE("ai schedule: initial tiers respect overrides, rank thresholds and significance") {
    const auto rules = ai::AiRules::defaults();
    const auto& s = rules.schedule;
    ai::Significance facts;
    facts.honor_rank = 2;
    CHECK(ai::significance(s, facts) == 10);
    CHECK(ai::initial_tier(s, 10, 31) == 3);
    CHECK(ai::initial_tier(s, 10, 30) == 2);
    CHECK(ai::initial_tier(s, 10, 10) == 1);
    facts.head_died = true;
    CHECK(ai::initial_tier(s, ai::significance(s, facts), 31) == 2);
    facts.player_link = true;
    CHECK(ai::initial_tier(s, ai::significance(s, facts), 31) == 1);
    CHECK(ai::initial_tier(s, ai::significance(s, facts), 1, 3) == 3);
    facts.claimant_or_candidate = true;
    facts.plotter_in_crisis = true;
    CHECK(ai::significance(s, facts) == 125);
}

TEST_CASE("ai schedule: an expiring search keeps its last chance and then starts a new pass") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(1), 2, 60);
    f.rules.budget.quota_wu = 225;
    f.rules.budget.carry_pm = 0;
    f.rules.schedule.frame_max_age_days = 1;
    Simulation sim(f.world);
    install(sim, f.rules, Plan::Idle);
    ai::Frame previous;
    previous.dynasty = DynastyId(0);
    previous.started = f.world.today();
    previous.goals[0] = static_cast<std::uint8_t>(ai::GoalKind::SecureLine);
    previous.pass_seed = 17;
    REQUIRE(f.world.set_ai_frame(previous));
    sim.restore_state(f.world, {});
    (void)sim.tick();
    REQUIRE(sim.pending_internal().size() == 1);
    const auto& pass = std::get<cmd::AgentDeliberated>(sim.pending_internal().front().payload);
    CHECK(pass.outcome == cmd::AgentPassOutcome::Complete);
    CHECK(sim.world().rng().save() == f.world.rng().save());
    (void)sim.tick();
    CHECK_FALSE(sim.world().find_ai_frame(DynastyId(0)));
    CHECK(sim.last_report().internal_commands.rejected == 0);

    Simulation blocked(f.world);
    install(blocked, f.rules, Plan::Search);
    (void)blocked.tick();
    REQUIRE(blocked.pending_internal().size() == 1);
    const auto& expired = std::get<cmd::AgentDeliberated>(blocked.pending_internal().front().payload);
    CHECK(expired.outcome == cmd::AgentPassOutcome::Complete);
    CHECK(expired.next_due == blocked.world().today() + 1);
    (void)blocked.tick();
    REQUIRE(blocked.last_report().internal_commands.rejected == 0);
    REQUIRE(blocked.pending_internal().size() == 1);
    const auto& fresh = std::get<cmd::AgentDeliberated>(blocked.pending_internal().front().payload);
    CHECK(fresh.frame.started == blocked.world().today());
    CHECK(fresh.frame.pass_seed != 17);
    CHECK(fresh.frame.step == 1);
}

TEST_CASE("ai schedule: an inactive game has no AI mutations or emissions") {
    Fixture f;
    Simulation normal(f.world);
    Simulation installed(f.world);
    install(installed, f.rules, Plan::Search);
    (void)normal.tick();
    (void)installed.tick();
    CHECK(installed.world().compute_hash() == normal.world().compute_hash());
    CHECK(installed.pending_internal().empty());
    CHECK(installed.last_report().wu_used == normal.last_report().wu_used);
}

TEST_CASE("ai schedule: daily counters account for partial passes carry and overdue budget deferrals") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(0), 1, 0);
    schedule(f, DynastyId(1), 2, 0);
    f.rules.budget.quota_wu = 225;
    auto counters = std::make_shared<ai::ScheduleCounters>();
    Simulation simulation(f.world);
    install(simulation, f.rules, Plan::Search, {}, counters);
    for (std::uint32_t day = 1; day <= 4; ++day) {
        (void)simulation.tick();
        CHECK(counters->date == simulation.world().today());
        CHECK(counters->wu_available == 225 + counters->carry_in);
        CHECK(counters->carry_out == simulation.world().ai().meta.wu_carry);
        CHECK(counters->scheduled == 2);
        CHECK(counters->passes == 1);
        CHECK(counters->oldest_overdue_days == static_cast<std::int32_t>(day));
        CHECK(counters->peak_overdue_days == static_cast<std::int32_t>(day));
        const auto run = std::ranges::find(simulation.last_report().systems, "ai.run", &SystemRun::name);
        REQUIRE(run != simulation.last_report().systems.end());
        CHECK(counters->wu_used == run->wu_used);
        if (day < 4) {
            CHECK(counters->wu_used == 220);
            CHECK(counters->carry_in == (day - 1) * 5);
            CHECK(counters->carry_out == day * 5);
            CHECK(counters->partial == 1);
            CHECK(counters->completed == 0);
            CHECK(counters->deferrals == 2);
            CHECK(counters->peak_wu_used == 220);
        } else {
            CHECK(counters->wu_used == 232);
            CHECK(counters->carry_in == 15);
            CHECK(counters->carry_out == 8);
            CHECK(counters->partial == 0);
            CHECK(counters->completed == 1);
            CHECK(counters->deferrals == 1);
            CHECK(counters->peak_wu_used == 232);
        }
    }
}

TEST_CASE("ai schedule: counters distinguish an unaffordable pass an idle day and an absent agent") {
    Fixture f;
    f.enable();
    schedule(f, DynastyId(0), 1, 0);
    schedule(f, DynastyId(1), 2, 0);
    f.rules.budget.quota_wu = 100;
    auto counters = std::make_shared<ai::ScheduleCounters>();
    Simulation blocked(f.world);
    install(blocked, f.rules, Plan::Idle, {}, counters);
    (void)blocked.tick();
    CHECK(counters->scheduled == 2);
    CHECK(counters->passes == 0);
    CHECK(counters->wu_used == 0);
    CHECK(counters->carry_out == 50);
    CHECK(counters->deferrals == 2);
    CHECK(counters->oldest_overdue_days == 1);

    Simulation missing(f.world);
    ai::install_ai_systems(missing, std::make_shared<const ai::AiRules>(f.rules), {}, counters);
    (void)missing.tick();
    CHECK(counters->scheduled == 0);
    CHECK(counters->deferrals == 0);
    CHECK(counters->oldest_overdue_days == 0);

    schedule(f, DynastyId(0), 1, 20);
    schedule(f, DynastyId(1), 2, 20);
    blocked.restore_state(f.world, {});
    CHECK(counters->date == kNoDate);
    CHECK(counters->peak_overdue_days == 0);
    (void)blocked.tick();
    CHECK(counters->scheduled == 0);
    CHECK(counters->passes == 0);
    CHECK(counters->deferrals == 0);
    CHECK(counters->carry_out == 50);
}

TEST_CASE("ai schedule: observation preserves commands WU world and save bytes and resets on restore") {
    Fixture f;
    f.enable();
    f.rules.budget.quota_wu = 225;
    auto counters = std::make_shared<ai::ScheduleCounters>();
    Simulation reference(f.world);
    Simulation observed(f.world);
    install(reference, f.rules, Plan::Search);
    install(observed, f.rules, Plan::Search, {}, counters);
    REQUIRE(observed.enable_telemetry(16).has_value());
    for (int day = 0; day < 6; ++day) {
        (void)reference.tick();
        (void)observed.tick();
        CHECK(observed.last_report().wu_used == reference.last_report().wu_used);
        CHECK(observed.world().compute_hash() == reference.world().compute_hash());
        CHECK(std::ranges::equal(observed.pending_internal(), reference.pending_internal()));
    }
    CHECK(observed.command_log() == reference.command_log());
    CHECK(serialize_save(observed.world(), observed.pending_internal()) ==
          serialize_save(reference.world(), reference.pending_internal()));
    CHECK(counters->peak_wu_used > 0);
    observed.restore_state(f.world, {});
    CHECK(counters->date == kNoDate);
    CHECK(counters->wu_used == 0);
    CHECK(counters->peak_wu_used == 0);
    CHECK(counters->peak_overdue_days == 0);

    observed.restore_state(Fixture{}.world, {});
    (void)observed.tick();
    CHECK(counters->date == observed.world().today());
    CHECK(counters->wu_available == 0);
    CHECK(counters->carry_in == 0);
    CHECK(counters->carry_out == 0);
    CHECK(counters->scheduled == 0);
}
}  // namespace
