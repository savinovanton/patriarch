#include "pat/sim/ai/goal_affinity.hpp"

#include <doctest/doctest.h>

#include <array>
#include <utility>

#include "ai_fixture.hpp"

namespace {
using namespace pat::sim;
using diplomacy::OfferKind;

TEST_CASE("treaty goal affinity: the responder owns the priority and a missing agent is distinct") {
    pat::test::dynasty_ai::Fixture f;
    const DynastyId responder{0};
    const DynastyId proposer{1};
    const ai::AiView recipient(f.world, responder, f.rules);
    CHECK_FALSE(ai::goal_affinity(recipient, responder, OfferKind::Alliance).has_value());
    f.enable();
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::Alliance) == 0);

    const ai::AiView other(f.world, proposer, f.rules);
    const auto set = [&](ai::GoalKind kind, std::int32_t utility) {
        ai::Goal row;
        row.dynasty = responder;
        row.goal = kind;
        row.utility = utility;
        REQUIRE(f.world.set_ai_goal(row));
    };
    set(ai::GoalKind::ProtectSelf, 490);
    set(ai::GoalKind::PreparePlot, 799);
    set(ai::GoalKind::GainFavor, 1000);
    CHECK_FALSE(ai::goal_affinity(other, responder, OfferKind::Alliance).has_value());
    CHECK(ai::goal_affinity(other, proposer, OfferKind::Alliance) == 0);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::Alliance) == 4);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::Pledge) == 4);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::ClaimSupport) == 7);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::Favor) == 10);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::Dissolve) == 0);
    CHECK(ai::goal_affinity(recipient, responder, OfferKind::MarriagePact) == 0);

    constexpr std::array<std::pair<std::int32_t, std::int32_t>, 8> examples{{
        {-ai::kMaxUtility, 0},
        {-1, 0},
        {0, 0},
        {99, 0},
        {100, 1},
        {999, 9},
        {1000, 10},
        {ai::kMaxUtility, 10},
    }};
    for (const auto& [value, expected] : examples) {
        CAPTURE(value);
        set(ai::GoalKind::ProtectSelf, value);
        CHECK(ai::goal_affinity(recipient, responder, OfferKind::Alliance) == expected);
    }
}
}  // namespace
