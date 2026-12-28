#include "pat/content/campaign.hpp"
#include "pat/sim/ai/budget.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"
#include "pat/sim/ai/invariants.hpp"
#include "pat/sim/ai/schedule.hpp"
#include "pat/sim/game/query.hpp"
#include "pat/sim/house_ai_mode.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/marriage_weddings.hpp"
#include "pat/sim/religion/faith_policy.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "ai_campaign_roster.hpp"

namespace {

using namespace pat;
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;

using Pair = std::pair<CharacterId, CharacterId>;

struct Quality {
    std::map<std::int32_t, std::uint64_t> scores;
    std::uint64_t likely = 0;
    std::uint64_t high = 0;
    std::uint64_t samples = 0;

    void add(const AcceptScore& score, const MarriageRules& rules, const ai::GoalsRules& goals) {
        ++scores[score.score];
        likely += forecast_of(rules, score) == Forecast::Likely ? 1U : 0U;
        high += score.score >= goals.match_norm ? 1U : 0U;
        ++samples;
    }
};

struct Wedding {
    bool valid = false;
    MatchEvaluation evaluation;
};

struct Observations {
    std::uint64_t proposals = 0;
    std::uint64_t inappropriate_player_proposals = 0;
    std::uint64_t weddings = 0;
    std::uint64_t valid_weddings = 0;
    std::uint64_t rejected_choices = 0;
    std::uint64_t passes = 0;
    std::uint64_t complete_passes = 0;
    std::uint64_t issued = 0;
    std::uint64_t explained = 0;
    std::uint64_t max_daily_wu = 0;
    std::uint64_t max_daily_passes = 0;
    Quality proposal_quality;
    Quality wedding_quality;
    std::map<Pair, DynastyId> initiators;
    std::map<family::BetrothalId, Wedding> pending_weddings;
    std::vector<std::uint64_t> active_day_ns;
    std::uint64_t timed_passes = 0;
    std::uint64_t timed_issued = 0;
};

bool enabled() {
    const auto* value = std::getenv("PAT_AI_DYNASTY_ACCEPTANCE");
    return value != nullptr && std::string_view(value) == "1";
}

bool planner_choice(CommandType tag) {
    return tag == CommandType::SendMarriageEnvoy || tag == CommandType::SetHeir ||
           tag == CommandType::SetEducation;
}

void observe_applied(const Simulation& simulation,
                     std::size_t first,
                     const ai::AiRules& rules,
                     Observations& result) {
    for (const auto& entry : simulation.command_log().entries().subspan(first)) {
        if (planner_choice(type_of(entry.command)) && entry.command.actor.valid() && !entry.accepted()) {
            ++result.rejected_choices;
        }
        if (const auto* wed = std::get_if<cmd::Wed>(&entry.command.payload)) {
            const auto found = result.pending_weddings.find(wed->betrothal);
            REQUIRE(found != result.pending_weddings.end());
            if (entry.accepted()) {
                ++result.weddings;
                result.valid_weddings += found->second.valid ? 1U : 0U;
                for (const auto& score : found->second.evaluation.scores) {
                    result.wedding_quality.add(score, *simulation.installed_rules().marriage, rules.goals);
                }
            }
            result.pending_weddings.erase(found);
        }
    }
}

std::pair<std::uint64_t, std::uint64_t> observe_pending(const Simulation& simulation,
                                                        const ai::AiRules& rules,
                                                        bool agents,
                                                        std::uint64_t available_wu,
                                                        Observations& result) {
    const auto& world = simulation.world();
    const auto& marriage = *simulation.installed_rules().marriage;
    const religion::ChurchFaithPolicy church(world);
    const FaithPolicy* faith = church.active_or(nullptr);
    std::set<CharacterId> reserved_people;
    std::set<std::pair<DynastyId, CommandType>> decisions;
    std::map<DynastyId, std::uint64_t> issued_by_house;
    std::vector<family::Negotiation> reserved;
    std::uint64_t daily_passes = 0;
    std::uint64_t daily_issued = 0;
    std::uint64_t daily_wu = 0;
    for (const auto& command : simulation.pending_internal()) {
        const auto tag = type_of(command);
        if (agents && planner_choice(tag) && command.actor.valid() && is_ai_managed(world, command.actor)) {
            CHECK(decisions.emplace(command.actor, tag).second);
            ++issued_by_house[command.actor];
            ++daily_issued;
        }
        if (const auto* envoy = std::get_if<cmd::SendMarriageEnvoy>(&command.payload)) {
            ++result.proposals;
            CHECK(reserved_people.insert(envoy->groom).second);
            CHECK(reserved_people.insert(envoy->bride).second);
            std::optional<family::Negotiation> terms;
            const auto denials = can_send_envoy(world,
                                                marriage,
                                                command.actor,
                                                envoy->groom,
                                                envoy->bride,
                                                envoy->dispensation != 0,
                                                faith,
                                                &terms,
                                                reserved);
            CHECK(denials.empty());
            REQUIRE(terms.has_value());
            const auto responder = family::negotiation_responder(*terms);
            // This observer series deliberately has no human inbox. Keep the denominator explicit.
            result.inappropriate_player_proposals +=
                game::is_player(world, responder) && !marriage.matchmaker.ai_may_propose_to_player ? 1U : 0U;
            const auto evaluation = evaluate_envoy_match(world, marriage, *terms);
            REQUIRE(evaluation.has_value());
            for (const auto& score : evaluation->scores) {
                CHECK(score.score == score.sum_of_terms());
                result.proposal_quality.add(score, marriage, rules.goals);
            }
            result.initiators[{envoy->groom, envoy->bride}] = command.actor;
            reserved.push_back(*terms);
        }
        if (const auto* wed = std::get_if<cmd::Wed>(&command.payload)) {
            const auto* betrothal = world.find_family_betrothal(wed->betrothal);
            REQUIRE(betrothal != nullptr);
            // Check before E8 applies Wed; a post-wedding query would correctly deny AlreadyMarried.
            const auto denials = check_marriage(world,
                                                marriage,
                                                betrothal->groom,
                                                betrothal->bride,
                                                {.dispensation = betrothal->dispensation != 0,
                                                 .actor = {},
                                                 .ignore_betrothal = betrothal->id},
                                                faith);
            CHECK(denials.empty());
            CHECK(validate_wed(world, marriage, *wed, faith).has_value());
            const auto initiator = result.initiators.find({betrothal->groom, betrothal->bride});
            REQUIRE(initiator != result.initiators.end());
            const auto evaluation = evaluate_match(
                world,
                marriage,
                betrothal->groom,
                betrothal->bride,
                betrothal->dowry_kop,
                make_match_context(
                    world, marriage, betrothal->groom_house, betrothal->bride_house, initiator->second));
            REQUIRE(evaluation.has_value());
            CHECK(result.pending_weddings.emplace(wed->betrothal, Wedding{denials.empty(), *evaluation})
                      .second);
        }
    }
    for (const auto& command : simulation.pending_internal()) {
        const auto* pass = std::get_if<cmd::AgentDeliberated>(&command.payload);
        if (pass == nullptr) {
            continue;
        }
        ++daily_passes;
        ++result.passes;
        result.complete_passes += pass->outcome == cmd::AgentPassOutcome::Complete ? 1U : 0U;
        daily_wu += pass->wu;
        CHECK(pass->issued == issued_by_house[pass->dynasty]);
        const auto* agent = world.find_ai_agent(pass->dynasty);
        REQUIRE(agent != nullptr);
        const auto* frame = world.find_ai_frame(pass->dynasty);
        const auto attention =
            ai::pass_attention(world, *agent, rules, frame ? frame->ap_reserved : std::uint16_t{});
        std::uint64_t spent = 0;
        std::uint64_t explained = 0;
        for (const auto& log : pass->log) {
            CHECK(log.outcome != ai::Outcome::Rejected);
            if (log.outcome != ai::Outcome::Issued) {
                continue;
            }
            ++explained;
            CHECK(log.reason != 0);
            CHECK(log.object != 0);
            CHECK(log.top[0].code != 0);
            CHECK(log.utility > 0);
            CHECK(log.ap == ai::attention_cost(rules.command_costs, static_cast<CommandType>(log.tag)));
            spent += log.ap;
        }
        CHECK(explained == pass->issued);
        CHECK(spent <= attention.allowance);
        CHECK(spent + pass->ap == attention.stock);
        result.explained += explained;
    }
    CHECK(daily_wu <= available_wu);
    result.issued += daily_issued;
    result.max_daily_wu = std::max(result.max_daily_wu, daily_wu);
    result.max_daily_passes = std::max(result.max_daily_passes, daily_passes);
    return {daily_passes, daily_issued};
}

void print_quality(std::uint64_t seed,
                   std::string_view mode,
                   std::string_view stage,
                   const Quality& quality,
                   const ai::GoalsRules& goals) {
    std::cout << "ai_dynasty_quality seed=" << seed << " mode=" << mode << " stage=" << stage
              << " denominator=two_house_scores samples=" << quality.samples
              << " forecast_likely=" << quality.likely << " forecast_likely_share="
              << (quality.samples == 0
                      ? 0.0
                      : static_cast<double>(quality.likely) / static_cast<double>(quality.samples))
              << " high_cutoff=" << goals.match_norm << " high=" << quality.high << " high_share="
              << (quality.samples == 0
                      ? 0.0
                      : static_cast<double>(quality.high) / static_cast<double>(quality.samples))
              << " histogram=";
    for (const auto& [score, count] : quality.scores) {
        std::cout << score << ':' << count << ',';
    }
    std::cout << '\n';
}

Observations run_series(const content::PreparedCampaign& prepared,
                        std::uint64_t seed,
                        bool agents,
                        const std::shared_ptr<const ai::AiRules>& rules) {
    auto world = prepared.world;
    REQUIRE_FALSE(game::player_dynasty(world).valid());
    if (agents) {
        REQUIRE(world.enable_ai(ai::Difficulty::Realistic, 0));
        const auto roster = tools::campaign_agents(world, *prepared.definition, *rules);
        REQUIRE(!roster.empty());
        const CommandContent commands{.ai = rules.get()};
        for (const auto& row : roster) {
            const Command order{{}, row.order};
            REQUIRE(validate(world, order, commands));
            apply(world, order, commands);
        }
    } else {
        REQUIRE_FALSE(world.ai_enabled());
    }
    auto simulation = content::assemble_session(prepared.session, std::move(world));
    if (agents) {
        runtime::PlannerRegistry planners;
        REQUIRE(planners.add(std::make_unique<runtime::DynastyPlanner>()));
        runtime::AgentRegistry registry;
        REQUIRE(registry.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
        ai::install_ai_systems(simulation, rules, std::move(registry));
    }
    const auto finish = Date::from_ymd(1723, 1, 1);
    const bool timed = agents && seed == 1;
    // One timing capture in the approved A/B series, using the existing system timer.
    if (timed) {
        REQUIRE(simulation.enable_telemetry(static_cast<std::size_t>(finish - simulation.world().today()) + 1)
                    .has_value());
    }
    Observations result;
    std::vector<bool> active_days;
    while (simulation.next_tick_date() < finish) {
        const auto log_begin = simulation.command_log().size();
        const auto available_wu =
            static_cast<std::uint64_t>(rules->budget.quota_wu) + simulation.world().ai().meta.wu_carry;
        const auto& report = simulation.tick();
        CAPTURE(seed);
        CAPTURE(agents);
        CAPTURE(report.date.days());
        REQUIRE_FALSE(game::player_dynasty(simulation.world()).valid());
        observe_applied(simulation, log_begin, *rules, result);
        const auto [passes, issued] = observe_pending(simulation, *rules, agents, available_wu, result);
        if (timed) {
            active_days.push_back(passes != 0);
            result.timed_passes += passes;
            result.timed_issued += issued;
        }
        if (agents) {
            const auto violations = ai::check_ai_invariants(simulation.world(), *rules);
            REQUIRE_MESSAGE(violations.empty(), (violations.empty() ? "" : violations.front()));
            CHECK(simulation.world().ai().meta.emit_rejected == 0);
        }
    }
    if (timed) {
        const auto snapshot = simulation.telemetry()->snapshot(true);
        const auto metric = std::ranges::find(snapshot.metrics, "system.ai.run", &core::MetricSummary::name);
        REQUIRE(metric != snapshot.metrics.end());
        REQUIRE(metric->history.size() == active_days.size());
        for (std::size_t index = 0; index < active_days.size(); ++index) {
            if (active_days[index]) {
                result.active_day_ns.push_back(metric->history[index].duration_ns);
            }
        }
    }
    CHECK(simulation.world().check_invariants().empty());
    CHECK(result.proposals > 0);
    CHECK(result.weddings > 0);
    CHECK(result.valid_weddings == result.weddings);
    CHECK(result.rejected_choices == 0);
    CHECK(result.inappropriate_player_proposals == 0);
    const std::string_view mode = agents ? "planner" : "background";
    std::cout << "ai_dynasty_acceptance seed=" << seed << " mode=" << mode
              << " interval=[1703-01-01,1723-01-01) calendar=Julian player=absent proposals="
              << result.proposals << " weddings=" << result.weddings << " valid=" << result.valid_weddings
              << " rejected_choices=" << result.rejected_choices
              << " inappropriate_player_proposals=" << result.inappropriate_player_proposals
              << " player_exposure_days=0 passes=" << result.passes
              << " complete_passes=" << result.complete_passes << " issued=" << result.issued
              << " explained=" << result.explained << " max_daily_wu=" << result.max_daily_wu << '\n';
    print_quality(seed, mode, "proposal", result.proposal_quality, rules->goals);
    print_quality(seed, mode, "wedding", result.wedding_quality, rules->goals);
    return result;
}

}  // namespace

TEST_CASE("ai dynasty acceptance: paired M1 twenty year background and planner series") {
    if (!enabled()) {
        return;
    }
    const auto rules = std::make_shared<const ai::AiRules>(ai::AiRules::defaults());
    std::uint64_t baseline_high = 0, baseline_samples = 0, planner_high = 0, planner_samples = 0;
    // Keep the ten seeds of the E7 dynasty reference; no additional exploratory worlds.
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        auto prepared = content::prepare_campaign(PATRIARCH_DATA_DIR, seed, std::nullopt, nullptr);
        REQUIRE_MESSAGE(prepared.has_value(), (prepared ? "" : prepared.error().message));
        REQUIRE(prepared.value().commands.empty());
        REQUIRE(prepared.value().session.marriage_rules != nullptr);
        const auto baseline = run_series(prepared.value(), seed, false, rules);
        const auto planner = run_series(prepared.value(), seed, true, rules);
        baseline_high += baseline.wedding_quality.high;
        baseline_samples += baseline.wedding_quality.samples;
        planner_high += planner.wedding_quality.high;
        planner_samples += planner.wedding_quality.samples;
        std::cout << "ai_dynasty_pair seed=" << seed << " wedding_delta="
                  << static_cast<std::int64_t>(planner.weddings) -
                         static_cast<std::int64_t>(baseline.weddings)
                  << '\n';
        if (seed == 1) {
            const auto timing = core::duration_distribution(planner.active_day_ns);
            REQUIRE(timing.samples > 0);
            REQUIRE(planner.timed_passes > 0);
            std::cout << "ai_dynasty_timing seed=1 metric=system.ai.run denominator=days_with_passes samples="
                      << timing.samples << " mean_ns=" << timing.mean_ns << " p95_ns=" << timing.p95_ns
                      << " max_ns=" << timing.max_ns << " passes=" << planner.timed_passes
                      << " complete_passes=" << planner.complete_passes << " issued=" << planner.timed_issued
                      << " max_simultaneous_passes=" << planner.max_daily_passes
                      << " mean_ns_per_pass=" << timing.total_ns / planner.timed_passes
                      << " active_day_target_ns=200000 target_met=" << (timing.mean_ns <= 200000) << '\n';
            CHECK(timing.mean_ns <= 200000);
        }
    }
    REQUIRE(baseline_samples > 0);
    REQUIRE(planner_samples > 0);
    // Compare the pooled two-house wedding scores, retaining each mode's own denominator.
    // The series has bounded counts; integer products avoid rounded-share comparisons.
    CHECK(planner_high * baseline_samples >= baseline_high * planner_samples);
    std::cout << "ai_dynasty_quality_pair seeds=10 stage=wedding denominator=two_house_scores"
              << " high_cutoff=" << rules->goals.match_norm << " background_high=" << baseline_high
              << " background_samples=" << baseline_samples << " planner_high=" << planner_high
              << " planner_samples=" << planner_samples << " high_share_not_lower="
              << (planner_high * baseline_samples >= baseline_high * planner_samples) << '\n';
}
