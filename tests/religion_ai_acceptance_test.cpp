#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "religion_ai_fixture.hpp"
#include "world_fixture.hpp"

namespace {
using namespace pat::test::religion_ai;
bool enabled() {
    const auto* gate = std::getenv("PAT_AI_FAITH_ACCEPTANCE");
    return gate && std::string_view(gate) == "1";
}
}  // namespace

TEST_CASE("religion ai acceptance: REL-A9 three houses twenty years and decision timing") {
    if (!enabled())
        return;
    Scene scene;
    const auto houses = scene.houses;
    const auto rules = std::make_shared<const rel::ReligionRules>(scene.religion);
    const auto traits = std::make_shared<const TraitCatalog>(scene.traits);
    const auto policies = std::make_shared<const ai::AiRules>(scene.policies);
    const auto court = std::make_shared<const CourtRules>(scene.court_rules);
    SimulationConfig config;
    config.traits = traits;
    config.court_rules = court;
    config.ai_rules = policies;
    Simulation simulation(std::move(scene.world), config);
    install_religion_systems(simulation, rules);
    const CommandContent content{
        .traits = traits.get(), .court = court.get(), .ai = policies.get(), .religion = rules.get()};
    const auto finish = date_plus_months(kStart, 240);
    std::array<std::uint32_t, 3> changes{};
    std::array<Date, 3> ready{};
    std::uint64_t measured_houses = 0, total_ns = 0, peak_ns = 0;
    std::size_t consumed = 0;
    std::uint32_t starts = 0, reason_rows = 0;
    while (simulation.world().today() < finish) {
        simulation.tick();
        const auto& world = simulation.world();
        // One call per actual eligible deciding house, in the same live snapshot as the
        // autonomous pass. No warmup, repeated microbenchmark, or extra campaign is run.
        for (const auto house : houses) {
            const auto row = world.dynasty_faith(house);
            if (!rel::stance_decision_slot(house, world.today(), *rules) || row.pending_target != 0 ||
                world.today() < row.cooldown_until || world.today() < row.locked_until)
                continue;
            const ai::AiView view(world, house, *policies, nullptr, nullptr, &content);
            const auto started = std::chrono::steady_clock::now();
            const auto decision = view.faith_stance();
            const auto ended = std::chrono::steady_clock::now();
            REQUIRE(decision);
            const auto ns = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(ended - started).count());
            total_ns += ns;
            peak_ns = std::max(peak_ns, ns);
            ++measured_houses;
        }
        const auto& log = simulation.command_log().entries();
        for (; consumed < log.size(); ++consumed) {
            const auto& entry = log[consumed];
            const auto tag = type_of(entry.command);
            if (tag != CommandType::SetFaithStance && tag != CommandType::ApplyFaithStance)
                continue;
            REQUIRE(entry.accepted());
            const auto house = tag == CommandType::SetFaithStance
                                   ? std::get<cmd::SetFaithStance>(entry.command.payload).house
                                   : std::get<cmd::ApplyFaithStance>(entry.command.payload).house;
            const auto found = std::ranges::find(houses, house);
            REQUIRE(found != houses.end());
            const auto index = static_cast<std::size_t>(found - houses.begin());
            if (tag == CommandType::SetFaithStance) {
                CHECK(entry.date >= ready[index]);
                ++starts;
                std::vector<rel::LogEntry> reasons;
                for (const auto& row : world.religion().log)
                    if (row.kind == rel::LogKind::AiStance && row.subject == house.value() &&
                        row.date == entry.date)
                        reasons.push_back(row);
                REQUIRE(reasons.size() == 3);
                CHECK(reasons[0].a != reasons[1].a);
                CHECK(reasons[1].a != reasons[2].a);
                CHECK(reasons[0].a != reasons[2].a);
                for (const auto& reason : reasons)
                    CHECK((reason.a >= 21701 && reason.a <= 21705));
                reason_rows += static_cast<std::uint32_t>(reasons.size());
            } else {
                ++changes[index];
                ready[index] = date_plus_months(entry.date, rules->stance_cooldown_years * 12);
                CHECK(world.dynasty_faith(house).cooldown_until == ready[index]);
            }
        }
    }
    const auto total_changes = changes[0] + changes[1] + changes[2];
    CHECK(total_changes <= 2);
    CHECK(simulation.world().religion().meta.stance_changes == total_changes);
    CHECK(changes[0] == 0);
    CHECK(changes[1] == 1);
    CHECK(changes[2] == 0);
    CHECK(reason_rows == starts * 3);
    REQUIRE(measured_houses > 0);
    CHECK(total_ns / measured_houses <= 200000);
    CHECK(peak_ns <= 200000);
    pat::test::require_valid(simulation.world());
    std::cout << "religion_ai_acceptance seed=7 houses=3 calendar_years=20 from=" << to_string(kStart)
              << " until=" << to_string(finish) << " changes=" << total_changes << " starts=" << starts
              << " reason_rows=" << reason_rows << " measured_deciding_houses=" << measured_houses
              << " total_decision_ns=" << total_ns
              << " mean_ns_per_deciding_house=" << total_ns / measured_houses
              << " peak_ns_per_deciding_house=" << peak_ns << " limit_ns_per_house=200000"
              << " fixture_only_prerequisite=schismatic_trait_faith_schism_80\n";
}
