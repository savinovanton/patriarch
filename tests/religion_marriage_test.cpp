#include "pat/sim/marriage_candidates.hpp"
#include "pat/sim/marriage_envoy.hpp"
#include "pat/sim/marriage_score.hpp"
#include "pat/sim/religion/systems.hpp"
#include "pat/sim/simulation.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

#include "marriage_test_fixture.hpp"

namespace {

using namespace pat::sim;
namespace rel = pat::sim::religion;

constexpr auto kMixedMarriage = static_cast<std::uint16_t>(rel::ReligionReason::MixedMarriage);

struct Scene : pat::test::marriage::Scene {
    std::shared_ptr<rel::ReligionRules> rules =
        std::make_shared<rel::ReligionRules>(rel::ReligionRules::defaults());

    explicit Scene(bool appoint_bride_head = true) {
        rules->favor_inertia_pm = 0;
        rules->favor_piety_k_pm = 0;
        rules->marriage_mixed_favor = -7;
        REQUIRE(world.set_dynasty_head(groom_house, groom));
        if (appoint_bride_head) {
            REQUIRE(world.set_dynasty_head(bride_house, person(bride_house, Sex::Male)));
        }
    }

    void enable_religion(DynastyId schism) {
        REQUIRE(world.enable_religion(*rules));
        if (schism.valid()) {
            auto row = world.dynasty_faith(schism);
            row.stance = rel::FaithStance::Schism;
            row.faith = rules->stance_costs[0].faith;
            row.favor_x100 = 2000;
            REQUIRE(world.set_dynasty_faith(row));
        }
    }

    family::BetrothalId engage() {
        const Command betroth{{}, cmd::Betroth{groom, bride, 0, bride_house, false}};
        REQUIRE(validate(world, betroth).has_value());
        apply(world, betroth);
        REQUIRE(world.family().betrothals.size() == 1);
        return world.family().betrothals.front().id;
    }
};

bool mixed_marriage_effect(const Command& command) {
    const auto* change = std::get_if<cmd::AdjustChurchFavor>(&command.payload);
    return change != nullptr && change->reason == kMixedMarriage;
}

}  // namespace

TEST_CASE("religion: mixed faith scores agree across envoy selection and candidate previews") {
    Scene scene;
    constexpr int mixed_penalty = 9;
    scene.rules->marriage_mixed_penalty = mixed_penalty;
    auto marriage = MarriageRules::defaults();
    marriage.score = {.faith_penalty_cap = 100};  // Make faith alone decide the response.

    bool groom_proposes = true;
    SUBCASE("the groom proposes") {}
    SUBCASE("the bride proposes") {
        groom_proposes = false;
    }
    const auto member = groom_proposes ? scene.groom : scene.bride;
    const auto mixed = groom_proposes ? scene.bride : scene.groom;
    const auto schism = groom_proposes ? scene.bride_house : scene.groom_house;
    const auto sex = groom_proposes ? Sex::Female : Sex::Male;
    const auto mixed_repeat = scene.person(schism, sex);
    const auto same = scene.person(scene.third_house, sex);
    REQUIRE(scene.world.set_dynasty_head(scene.third_house, same));
    scene.enable_religion(schism);

    const auto proposer = groom_proposes ? MatchSide::Groom : MatchSide::Bride;
    const auto responder = groom_proposes ? MatchSide::Bride : MatchSide::Groom;
    CandidateQuery query{};
    query.member = member;
    const auto candidates = find_candidates(scene.world, marriage, query);
    const AdultEnvoyQuery offers(scene.world, marriage, member, nullptr, {});
    REQUIRE(offers.ready());
    EnvoyScoreQuery fast(scene.world, marriage, member);
    // Reuse a house and then return to it after evaluating an offer with a different faith.
    for (const auto candidate : {mixed, mixed_repeat, same, mixed}) {
        CAPTURE(candidate.value());
        const auto terms = offers.offer(candidate);
        REQUIRE(terms.has_value());
        const auto context = make_match_context(
            scene.world, marriage, terms->groom_house, terms->bride_house, terms->initiator);
        const auto ordinary =
            evaluate_match(scene.world, marriage, terms->groom, terms->bride, terms->dowry_kop, context);
        const auto envoy = evaluate_envoy_match(scene.world, marriage, *terms);
        REQUIRE(ordinary.has_value());
        REQUIRE(envoy.has_value());
        const auto penalty = candidate == same ? 0 : mixed_penalty;
        for (const auto side : {proposer, responder}) {
            const auto one_side = evaluate_envoy_side(scene.world, marriage, *terms, side);
            REQUIRE(one_side.has_value());
            CHECK(ordinary->score(side).faith_part == -penalty);
            CHECK(ordinary->score(side).accepted == (candidate == same));
            CHECK(*one_side == ordinary->score(side));
            CHECK(envoy->score(side) == ordinary->score(side));
        }

        const auto scored = fast.evaluate(*terms, true);
        REQUIRE(scored.has_value());
        CHECK(scored->match_value == ordinary->score(proposer).score);
        CHECK(scored->would_accept == ordinary->score(responder).accepted);

        const auto preview = std::ranges::find(candidates.rows, candidate, &MarriageCandidate::person);
        REQUIRE(preview != candidates.rows.end());
        CHECK(preview->available());
        CHECK(preview->dowry_kop == terms->dowry_kop);
        CHECK(preview->score == ordinary->score(proposer));
        CHECK(preview->forecast == forecast_of(marriage, ordinary->score(responder)));
    }
}

TEST_CASE("religion: an extinct supporting house cannot retain or receive a mixed wedding charge") {
    Scene scene(false);
    scene.enable_religion(scene.groom_house);
    const Command wed{{}, cmd::Wed{scene.engage()}};
    Simulation simulation(scene.world);
    install_religion_systems(simulation, scene.rules);
    simulation.restore_state(scene.world, {wed});
    const auto& result = simulation.tick();
    REQUIRE(result.internal_commands.applied == 1);
    REQUIRE(simulation.world().dynasty_extinct(scene.bride_house));
    CHECK(simulation.world().characters().dynasty[scene.bride.index()] == scene.groom_house);
    CHECK(std::ranges::none_of(simulation.pending_internal(), mixed_marriage_effect));
    CHECK(simulation.tick().internal_commands.rejected == 0);
}

TEST_CASE("religion: applied weddings charge only the supporting house identified at the wedding") {
    Scene scene;
    DynastyId schism = scene.bride_house;
    DynastyId recipient = scene.groom_house;
    bool religion_enabled = true;
    bool convert_after_wedding = false;
    bool direct_marriage = false;

    SUBCASE("the groom's house supports the church") {}
    SUBCASE("the bride's original house supports the church") {
        schism = scene.groom_house;
        recipient = scene.bride_house;
    }
    SUBCASE("the schism house changes faith after the wedding in the same batch") {
        convert_after_wedding = true;
    }
    SUBCASE("both houses share one faith") {
        schism = {};
        recipient = {};
    }
    SUBCASE("religion is disabled") {
        religion_enabled = false;
        recipient = {};
    }
    SUBCASE("a direct scenario marriage is not a wedding command") {
        direct_marriage = true;
        recipient = {};
    }

    if (religion_enabled) {
        scene.enable_religion(schism);
    }
    std::vector<Command> pending;
    if (direct_marriage) {
        pending.push_back({{}, cmd::Marry{scene.groom, scene.bride}});
    } else {
        const Command wed{{}, cmd::Wed{scene.engage()}};
        pending.push_back(wed);
        pending.push_back(wed);  // Rejected because the first wedding consumed the betrothal.
    }
    if (convert_after_wedding) {
        pending.push_back({{},
                           cmd::ApplyFaithStance{schism,
                                                 static_cast<std::uint8_t>(rel::FaithStance::Support),
                                                 scene.rules->stance_costs[1].faith,
                                                 cmd::ApplyFaithStance::kEvent}});
    }
    const auto original_favor = scene.world.dynasty_faith(recipient).favor_x100;
    const auto other_favor = scene.world.dynasty_faith(schism).favor_x100;
    Simulation simulation(scene.world);
    install_religion_systems(simulation, scene.rules);
    simulation.restore_state(scene.world, std::move(pending));
    const auto& boundary = simulation.tick();
    CHECK(boundary.internal_commands.applied == (convert_after_wedding ? 2U : 1U));
    CHECK(boundary.internal_commands.rejected == (direct_marriage ? 0U : 1U));
    CHECK(simulation.world().characters().spouse[scene.groom.index()] == scene.bride);
    if (!direct_marriage) {
        REQUIRE(simulation.world().family().marriages.size() == 1);
        CHECK(simulation.world().family().marriages.front().bride_house == scene.bride_house);
        CHECK(simulation.world().characters().dynasty[scene.bride.index()] == scene.groom_house);
    }
    if (convert_after_wedding) {
        CHECK(simulation.world().dynasty_faith(schism).stance == rel::FaithStance::Support);
    }

    const auto emitted = simulation.pending_internal();
    CHECK(std::ranges::count_if(emitted, mixed_marriage_effect) == (recipient.valid() ? 1 : 0));
    if (recipient.valid()) {
        const auto effect = std::ranges::find_if(emitted, mixed_marriage_effect);
        REQUIRE(effect != emitted.end());
        CHECK_FALSE(effect->actor.valid());
        const auto penalty = scene.rules->marriage_mixed_favor * 100;
        CHECK(std::get<cmd::AdjustChurchFavor>(effect->payload) ==
              cmd::AdjustChurchFavor{recipient, penalty, kMixedMarriage});
        CHECK(simulation.world().dynasty_faith(recipient).favor_x100 == original_favor);

        const auto& next = simulation.tick();
        CHECK(next.internal_commands.applied == 1);
        CHECK(next.internal_commands.rejected == 0);
        CHECK(simulation.world().dynasty_faith(recipient).favor_x100 == original_favor + penalty);
        CHECK(simulation.world().dynasty_faith(schism).favor_x100 == other_favor);
        CHECK(std::ranges::none_of(simulation.pending_internal(), mixed_marriage_effect));
    }
}
