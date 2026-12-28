#include "pat/sim/ai/command_sink.hpp"
#include "pat/sim/ai/court_planner.hpp"
#include "pat/sim/ai/dynasty_planner.hpp"
#include "pat/sim/ai/political_planner.hpp"
#include "pat/sim/crisis_rules.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "../tools/simcli/ai_command_digest.hpp"
#include "marriage_matchmaker_fixture.hpp"

namespace {
using namespace pat::sim;
namespace runtime = pat::sim::ai::runtime;
using pat::core::Fixed32;

struct PrivacyScene : pat::test::marriage::MatchmakerScene {
    ai::AiRules policies = ai::AiRules::defaults();
    crisis::CrisisRules crisis_rules = crisis::CrisisRules::defaults();
    CharacterId foreign_head;
    crisis::PlotId hidden_plot = 0;

    explicit PrivacyScene(ai::Difficulty difficulty) {
        foreign_head = person(third_house, Sex::Male);
        REQUIRE(world.set_dynasty_head(third_house, foreign_head));
        world.add_honor(bride_house, 80);
        REQUIRE(world.enable_economy(groom_house));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(groom_house), 100000));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(bride_house), 100));
        REQUIRE(world.set_initial_treasury(economy::AccountRef::of(third_house), 200));
        crisis::Realm realm;
        realm.enabled = 1;
        realm.throne_house = groom_house;
        realm.line_house = groom_house;
        realm.emperor = groom;
        realm.reign_start = world.today();
        REQUIRE(world.set_crisis_realm(realm));
        crisis::Plot plot;
        plot.organizer = third_house;
        plot.organizer_char = foreign_head;
        plot.candidate = foreign_head;
        plot.target = groom;
        plot.created = world.today();
        plot.secrecy_x100 = 6700;
        const auto id = world.add_crisis_plot(plot);
        REQUIRE(id.has_value());
        hidden_plot = *id;
        REQUIRE(world.enable_ai(difficulty, 0));
        ai::Agent agent;
        agent.dynasty = groom_house;
        agent.due = world.today();
        agent.base_tier = agent.tier = 1;
        REQUIRE(world.set_ai_agent(agent));
        REQUIRE(world.set_crisis_stance({groom_house, crisis::Stance::Loyalist, 4000, world.today()}));
        // Keep attention and tie-breaking identical; neither foreign owner is an active agent.
        REQUIRE_FALSE(world.find_ai_agent(bride_house));
        REQUIRE_FALSE(world.find_ai_agent(third_house));
    }

    [[nodiscard]] CommandContent content() const {
        return {.marriage = &rules, .crisis = &crisis_rules, .ai = &policies};
    }

    void private_profile(unsigned permutation) {
        const std::array houses{bride_house, third_house};
        const std::array people{bride, foreign_head};
        for (std::size_t i = 0; i < houses.size(); ++i) {
            const auto value =
                static_cast<std::int32_t>(100 + ((permutation + static_cast<unsigned>(i)) % 8) * 100);
            const auto account = economy::AccountRef::of(houses[i]);
            const auto delta = value - world.treasury(account);
            REQUIRE(world.post_money(account, economy::LedgerCode::TaxNobility, delta) == delta);
            crisis::Suspicion suspicion;
            suspicion.dynasty = houses[i];
            suspicion.value_x100 = value;
            suspicion.since = world.today();
            REQUIRE(world.set_crisis_suspicion(suspicion));
            REQUIRE(world.set_crisis_stance({houses[i], crisis::Stance::Plotter, -value, world.today()}));
            world.set_character_loyalty_head(people[i], Fixed32::from_int(-value / 100));
            world.set_character_loyalty_emperor(people[i], Fixed32::from_int(value / 100));
        }
        auto plot = *world.find_crisis_plot(hidden_plot);
        plot.secrecy_x100 = static_cast<std::int32_t>(1200 + permutation * 700);
        REQUIRE(world.update_crisis_plot(plot));
        auto member = world.crisis_plot_members(hidden_plot).front();
        member.contrib[0] = static_cast<std::int16_t>(permutation + 1);
        REQUIRE(world.update_crisis_plot_member(member));
        REQUIRE(
            world.add_opinion(bride, foreign_head, Fixed32::from_int(-static_cast<int>(permutation) - 1), 1));
    }
};

std::vector<Command> decisions(const PrivacyScene& scene) {
    runtime::PlannerRegistry planners;
    REQUIRE(planners.add(std::make_unique<runtime::DynastyPlanner>()));
    REQUIRE(planners.add(std::make_unique<runtime::CourtPlanner>()));
    REQUIRE(planners.add(std::make_unique<runtime::PoliticalPlanner>()));
    runtime::AgentRegistry agents;
    REQUIRE(agents.add(std::make_unique<runtime::DynastyAgent>(std::move(planners))));
    pat::core::Arena scratch;
    WorkBudget budget;
    budget.reset(100000);
    SerialExecutor executor;
    std::vector<Command> emitted;
    TickContext tick{scene.world.today(), {}, 0, scratch, budget, executor, emitted};
    const std::array selected{scene.groom_house};
    runtime::run_passes(scene.world, selected, agents, scene.policies, scene.content(), tick);
    return emitted;
}

std::vector<std::uint8_t> command_bytes(std::span<const Command> commands) {
    pat::core::ByteWriter bytes;
    for (const auto& order : commands) {
        write_command(bytes, order);
    }
    return bytes.take();
}
}  // namespace

TEST_CASE("ai privacy: real planner emissions ignore private foreign permutations") {
    // This is a synchronized decision regression, not the eight-seed campaign acceptance run.
    for (const auto difficulty :
         {ai::Difficulty::Friendly, ai::Difficulty::Realistic, ai::Difficulty::Ruthless}) {
        PrivacyScene original(difficulty);
        original.private_profile(0);
        for (unsigned permutation = 1; permutation < 8; ++permutation) {
            INFO("difficulty: ", static_cast<int>(difficulty));
            INFO("private permutation: ", permutation);
            auto left = original;
            auto right = original;
            right.private_profile(permutation);
            REQUIRE(left.world.compute_hash() != right.world.compute_hash());
            pat::simcli::AiCommandDigest left_digest;
            pat::simcli::AiCommandDigest right_digest;
            for (int decision = 0; decision < 3; ++decision) {
                REQUIRE(left.world.today() == right.world.today());
                const ai::AiView a(left.world, left.groom_house, left.policies);
                const ai::AiView b(right.world, right.groom_house, right.policies);
                for (const auto house : {left.bride_house, left.third_house}) {
                    REQUIRE(a.house(house).has_value());
                    REQUIRE(b.house(house).has_value());
                    CHECK(a.house(house)->wealth == b.house(house)->wealth);
                    CHECK_FALSE(b.house(house)->treasury.has_value());
                    CHECK_FALSE(b.house(house)->suspicion.has_value());
                    CHECK_FALSE(b.house(house)->loyalty.has_value());
                    CHECK_FALSE(b.house(house)->stance.has_value());
                }
                CHECK_FALSE(a.plot(left.hidden_plot).has_value());
                CHECK_FALSE(b.plot(right.hidden_plot).has_value());
                CHECK_FALSE(b.person(right.foreign_head)->loyalty_head.has_value());
                CHECK_FALSE(b.person(right.foreign_head)->loyalty_emperor.has_value());
                CHECK_FALSE(b.opinion(right.bride, right.foreign_head).has_value());
                const auto expected = decisions(left);
                const auto actual = decisions(right);
                // Metadata alone cannot satisfy this regression: a real domain action must issue.
                REQUIRE(std::ranges::any_of(expected, [](const auto& order) {
                    return type_of(order) == CommandType::SendMarriageEnvoy;
                }));
                CHECK(command_bytes(expected) == command_bytes(actual));
                for (const auto& order : expected)
                    left_digest.append(left.world.today(), order);
                for (const auto& order : actual)
                    right_digest.append(right.world.today(), order);
                CHECK(left_digest.value() == right_digest.value());
                // No foreign-owner response is executed: it could legitimately expose its state.
                // Both read-only planner snapshots advance on the same calendar boundary.
                (void)left.world.advance_day();
                (void)right.world.advance_day();
            }
        }
    }
}

TEST_CASE("ai command digest: the last boundary counts race receipts once without a further tick") {
    const std::array<Command, 3> pending{Command{{}, cmd::AgentCommandRejected{}},
                                         Command{DynastyId(0), cmd::AdjustHonor{DynastyId(0), 1}},
                                         Command{{}, cmd::AgentCommandRejected{}}};
    CHECK(pat::simcli::observed_race_rejections(3, pending) == 5);
    CHECK(pat::simcli::observed_race_rejections(5, {}) == 5);
    CHECK(pat::simcli::observed_race_rejections(0xffffffffU, pending) == 0x100000001ULL);
}

TEST_CASE("ai command digest: canonical bytes include date actor payload and emission order") {
    const auto day = Date::from_ymd(1703, 1, 1);
    const Command first{DynastyId(0), cmd::AdjustHonor{DynastyId(0), 1}};
    const Command second{DynastyId(1), cmd::AdjustHonor{DynastyId(1), 2}};
    pat::simcli::AiCommandDigest digest;
    digest.append(day, first);
    digest.append(day + 1, second);
    pat::core::ByteWriter canonical;
    canonical.i32(day.days());
    write_command(canonical, first);
    canonical.i32((day + 1).days());
    write_command(canonical, second);
    CHECK(digest.value() == pat::core::hash_bytes(canonical.data()));
    pat::simcli::AiCommandDigest changed_date;
    changed_date.append(day + 1, first);
    changed_date.append(day + 1, second);
    CHECK(digest.value() != changed_date.value());
    pat::simcli::AiCommandDigest reversed;
    reversed.append(day + 1, second);
    reversed.append(day, first);
    CHECK(digest.value() != reversed.value());
    auto other_actor = first;
    other_actor.actor = DynastyId(2);
    pat::simcli::AiCommandDigest changed_actor;
    changed_actor.append(day, other_actor);
    changed_actor.append(day + 1, second);
    CHECK(digest.value() != changed_actor.value());
    pat::simcli::AiCommandDigest changed_payload;
    changed_payload.append(day, {first.actor, cmd::AdjustHonor{DynastyId(0), 3}});
    changed_payload.append(day + 1, second);
    CHECK(digest.value() != changed_payload.value());
}
