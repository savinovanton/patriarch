#include "pat/core/telemetry.hpp"
#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
using pat::test::dynasty_ai::Fixture;
namespace runtime = pat::sim::ai::runtime;

bool acceptance_enabled() {
    const auto* value = std::getenv("PAT_AI_SCHEDULE_ACCEPTANCE");
    return value && std::string_view(value) == "1";
}

// Reproducible scheduler calibration, not a domain-planner benchmark. A pass has 94 candidate
// evaluations at tier 1, 47 at tier 2, and 8 at tier 3, plus a real validated education command.
// All progress is in the persisted frame; the only artificial delay is in this test agent.
class WorkloadAgent final : public runtime::Agent {
public:
    WorkloadAgent(std::vector<CharacterId> children, bool delayed)
        : children_(std::move(children)), delayed_(delayed) {}
    ai::AgentKind kind() const override { return ai::AgentKind::Dynasty; }
    void perceive(runtime::PassContext&, runtime::Knowledge&) override {}
    void deliberate(runtime::PassContext&, const runtime::Knowledge&, runtime::GoalSet& goals) override {
        ai::Goal goal;
        goal.goal = ai::GoalKind::SecureLine;
        goal.utility = 1000;
        goals.push_back(goal);
    }
    runtime::StepResult
    act(runtime::PassContext& context, const runtime::GoalSet&, runtime::PlanFrame& frame) override {
        if (delayed_) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto people = context.view.people();
        REQUIRE(!people.empty());
        const auto limit = context.tier == 3 ? std::size_t(8) : context.candidate_limit(94);
        frame.planner = ai::PlannerId::Dynasty;
        while (frame.step < limit) {
            if (!context.wu.try_spend(static_cast<std::uint64_t>(context.rules.budget.marriage_wu))) {
                return runtime::StepResult::NeedMoreBudget;
            }
            const auto person = context.view.person(people[frame.step % people.size()]);
            REQUIRE(person.has_value());
            const auto key = ai::object_key(ai::ObjKind::Person, person->id.value());
            const auto score = static_cast<std::int32_t>(
                (context.pass_seed ^ person->id.value() ^ static_cast<std::uint64_t>(person->born.days())) %
                1000);
            if (frame.best_key == 0 || score > frame.best_score) {
                frame.best_key = key;
                frame.best_score = score;
            }
            frame.cursor = key;
            ++frame.step;
        }
        const auto result =
            context.out.emit(cmd::SetEducation{children_[context.view.viewer().value()],
                                               static_cast<std::uint8_t>(1 + frame.best_score % 4),
                                               {}},
                             frame.goals[0],
                             frame.best_key);
        if (result == runtime::EmitResult::NeedMoreBudget) {
            return runtime::StepResult::NeedMoreBudget;
        }
        // AP depletion is valid in a long calibration; it is not a WU deferral.
        CHECK((result == runtime::EmitResult::Issued || result == runtime::EmitResult::NoAp));
        return runtime::StepResult::Done;
    }
    void explain(runtime::PassContext&, const runtime::PlanFrame&) const override {}

private:
    std::vector<CharacterId> children_;
    bool delayed_;
};

std::vector<CharacterId> prepare(Fixture& f, std::uint32_t count) {
    std::vector<CharacterId> children{CharacterId(3), CharacterId(4), CharacterId(5)};
    for (std::uint32_t i = 3; i < count; ++i) {
        const auto house = f.world.create_dynasty(pat::core::StringId(i));
        REQUIRE(house == DynastyId(i));
        CharacterInit member;
        member.dynasty = house;
        member.birth_date = Date::from_ymd(1670, 1, 1);
        const auto head = f.world.create_character(member);
        REQUIRE(f.world.set_dynasty_head(house, head));
        member.father = head;
        member.birth_date = Date::from_ymd(1695, 1, 1);
        children.push_back(f.world.create_character(member));
        REQUIRE(children.back().valid());
    }
    f.execute({{}, cmd::SetAiOptions{}});
    for (std::uint32_t i = 0; i < count; ++i) {
        cmd::ConfigureAgent command;
        command.dynasty = DynastyId(i);
        command.base_tier = static_cast<std::uint8_t>(count == 100 ? (i < 10 ? 1 : (i < 40 ? 2 : 3)) : 1);
        f.execute({{}, command});
    }
    return children;
}

void install_workload(Simulation& simulation,
                      const Fixture& f,
                      const std::vector<CharacterId>& children,
                      bool delayed,
                      std::shared_ptr<ai::ScheduleCounters> counters) {
    runtime::AgentRegistry registry;
    REQUIRE(registry.add(std::make_unique<WorkloadAgent>(children, delayed)));
    ai::install_ai_systems(
        simulation, std::make_shared<const ai::AiRules>(f.rules), std::move(registry), std::move(counters));
}

const pat::core::MetricSummary& metric(const pat::core::TelemetrySnapshot& snapshot, std::string_view name) {
    const auto found = std::ranges::find(snapshot.metrics, name, &pat::core::MetricSummary::name);
    REQUIRE(found != snapshot.metrics.end());
    return *found;
}

TEST_CASE("ai schedule acceptance: AI-A2 artificial delay preserves commands and hashes" *
          doctest::skip(!acceptance_enabled())) {
#ifndef NDEBUG
    FAIL("PAT_AI_SCHEDULE_ACCEPTANCE requires an optimized build");
#endif
    Fixture f;
    f.rules.budget.quota_wu = 1000;
    f.rules.budget.carry_pm = 0;
    const auto children = prepare(f, 4);
    auto counters = std::make_shared<ai::ScheduleCounters>();
    Simulation normal(f.world);
    Simulation delayed(f.world);
    install_workload(normal, f, children, false, {});
    install_workload(delayed, f, children, true, counters);
    REQUIRE(delayed.enable_telemetry(28).has_value());
    std::uint64_t partial = 0;
    for (int day = 0; day < 28; ++day) {
        (void)normal.tick();
        (void)delayed.tick();
        REQUIRE(normal.last_report().internal_commands.rejected == 0);
        REQUIRE(delayed.last_report().internal_commands.rejected == 0);
        CHECK(normal.last_report().wu_used == delayed.last_report().wu_used);
        CHECK(normal.world().compute_hash() == delayed.world().compute_hash());
        CHECK(std::ranges::equal(normal.pending_internal(), delayed.pending_internal()));
        partial += counters->partial;
    }
    CHECK(partial > 0);
    CHECK(normal.command_log() == delayed.command_log());
    CHECK(serialize_save(normal.world(), normal.pending_internal()) ==
          serialize_save(delayed.world(), delayed.pending_internal()));
    CHECK(ai::check_ai_invariants(delayed.world(), f.rules).empty());
    std::printf("AI-A2: days=28 artificial_delay_ms=1 partial=%" PRIu64 " hash=%" PRIu64 "\n",
                partial,
                delayed.world().compute_hash().total);
}

TEST_CASE("ai schedule acceptance: AI-A3 100 mixed-tier agents meet the daily time budget" *
          doctest::skip(!acceptance_enabled())) {
#ifndef NDEBUG
    FAIL("PAT_AI_SCHEDULE_ACCEPTANCE requires an optimized build");
#endif
    Fixture f;
    const auto children = prepare(f, 100);
    REQUIRE(f.world.ai().agents.size() == 100);
    REQUIRE(std::ranges::count(f.world.ai().agents, 1, &ai::Agent::tier) == 10);
    REQUIRE(std::ranges::count(f.world.ai().agents, 2, &ai::Agent::tier) == 30);
    REQUIRE(std::ranges::count(f.world.ai().agents, 3, &ai::Agent::tier) == 60);
    auto counters = std::make_shared<ai::ScheduleCounters>();
    Simulation simulation(f.world);
    install_workload(simulation, f, children, false, counters);
    constexpr int kDays = 360;
    REQUIRE(simulation.enable_telemetry(kDays).has_value());
    std::uint64_t wu = 0;
    std::uint64_t deferrals = 0;
    std::uint64_t passes = 0;
    for (int day = 0; day < kDays; ++day) {
        (void)simulation.tick();
        REQUIRE(simulation.last_report().internal_commands.rejected == 0);
        CHECK(counters->wu_used <= counters->wu_available);
        wu += counters->wu_used;
        deferrals += counters->deferrals;
        passes += counters->passes;
    }
    CHECK(ai::check_ai_invariants(simulation.world(), f.rules).empty());
    const auto snapshot = simulation.telemetry()->snapshot(true);
    REQUIRE(snapshot.frames == kDays);
    const auto& schedule = metric(snapshot, "system.ai.schedule").history;
    const auto& run = metric(snapshot, "system.ai.run").history;
    REQUIRE(schedule.size() == kDays);
    REQUIRE(run.size() == kDays);
    std::vector<std::uint64_t> daily;
    daily.reserve(kDays);
    for (std::size_t day = 0; day < schedule.size(); ++day) {
        daily.push_back(schedule[day].duration_ns + run[day].duration_ns);
    }
    const auto timing = pat::core::duration_distribution(daily);
    std::printf("AI-A3: days=%d agents=100 tiers=10/30/60 mean_ns=%" PRIu64 " peak_ns=%" PRIu64
                " wu_total=%" PRIu64 " wu_peak=%" PRIu64 " passes=%" PRIu64 " deferrals=%" PRIu64
                " overdue_peak_days=%d\n",
                kDays,
                timing.mean_ns,
                timing.max_ns,
                wu,
                counters->peak_wu_used,
                passes,
                deferrals,
                counters->peak_overdue_days);
    CHECK(timing.mean_ns <= 1'000'000);
    CHECK(timing.max_ns <= 3'000'000);
}
}  // namespace
