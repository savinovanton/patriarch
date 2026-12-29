#include "pat/sim/game/tables.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>

#include "state_sections_fixture.hpp"
#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;

namespace {

World history_world() {
    World world(Date::from_ymd(1703, 1, 1), 7);
    REQUIRE(world.enable_dynasty_mode());
    // One year supplies every score key, plus one distinct key refused at the row limit.
    for (std::size_t i = 0; i <= kMaxScoreRows; ++i) {
        REQUIRE(world.create_dynasty(pat::core::StringId(static_cast<std::uint32_t>(i + 1))) ==
                DynastyId(static_cast<std::uint32_t>(i)));
    }
    CharacterInit init;
    init.dynasty = DynastyId(0);
    init.birth_date = Date::from_ymd(1680, 1, 1);
    REQUIRE(world.create_character(init).valid());
    pat::test::start_game(world, DynastyId(0));
    return world;
}

KeyDecision history_decision(const World& world, std::uint8_t weight = 5) {
    KeyDecision row;
    row.date = world.today();
    row.tag = 78;
    row.weight = weight;
    row.after_due = world.today();
    return row;
}

void check_history_capacity(const World& world) {
    CHECK(world.game().decisions.size() <= world.game().decisions.capacity());
    CHECK(world.game().decisions.capacity() <= kMaxKeyDecisions);
    CHECK(world.game().scores.size() <= world.game().scores.capacity());
    CHECK(world.game().scores.capacity() <= kMaxScoreRows);
}

void fill_histories(World& world, std::size_t decisions, std::size_t scores) {
    while (world.game().decisions.size() < decisions) {
        REQUIRE(world.append_key_decision(history_decision(world)).outcome == DecisionOutcome::Stored);
        check_history_capacity(world);
    }
    while (world.game().scores.size() < scores) {
        // Descending arrival exercises insertion before the existing ordered rows.
        const auto id = static_cast<std::uint32_t>(kMaxScoreRows - world.game().scores.size() - 1);
        REQUIRE(world.set_score_snapshot({1703, DynastyId(id), static_cast<std::int32_t>(id)}));
        check_history_capacity(world);
    }
}

void replace_at_capacity(World& world) {
    const auto* decisions = world.game().decisions.data();
    const auto* scores = world.game().scores.data();
    const auto decision_capacity = world.game().decisions.capacity();
    const auto score_capacity = world.game().scores.capacity();

    const auto heavy = world.append_key_decision(history_decision(world, 9));
    CHECK(heavy.outcome == DecisionOutcome::Evicted);
    CHECK(heavy.evicted == 1);
    CHECK(heavy.seq == kMaxKeyDecisions + 1);
    CHECK(world.find_key_decision(1) == nullptr);
    const auto light = world.append_key_decision(history_decision(world, 1));
    CHECK(light.outcome == DecisionOutcome::Dropped);
    const auto equal = world.append_key_decision(history_decision(world));
    CHECK(equal.outcome == DecisionOutcome::Evicted);
    CHECK(equal.evicted == 2);
    CHECK(equal.seq == kMaxKeyDecisions + 2);

    DecisionSnapshot after;
    after.score = 123;
    REQUIRE(world.complete_key_decision(3, after));
    CHECK(world.find_key_decision(3)->after == after);
    CHECK_FALSE(world.complete_key_decision(3, after));
    REQUIRE(world.set_score_snapshot({1703, DynastyId(0), 456}));
    CHECK(world.find_score_snapshot(1703, DynastyId(0))->score == 456);
    CHECK_FALSE(world.set_score_snapshot({1703, DynastyId(static_cast<std::uint32_t>(kMaxScoreRows)), 1}));

    CHECK(world.game().decisions.size() == kMaxKeyDecisions);
    CHECK(world.game().scores.size() == kMaxScoreRows);
    CHECK(world.game().decisions.data() == decisions);
    CHECK(world.game().scores.data() == scores);
    CHECK(world.game().decisions.capacity() == decision_capacity);
    CHECK(world.game().scores.capacity() == score_capacity);
    check_history_capacity(world);
    for (std::size_t i = 0; i < kMaxScoreRows; ++i) {
        CHECK(world.game().scores[i].dynasty == DynastyId(static_cast<std::uint32_t>(i)));
    }
    pat::test::require_valid(world);
}

}  // namespace

TEST_CASE("game history: bounded growth continues deterministically after a mid-growth save") {
    auto continuous = history_world();
    CHECK(continuous.game().decisions.capacity() == 0);
    CHECK(continuous.game().scores.capacity() == 0);
    fill_histories(continuous, 1, 1);
    CHECK(continuous.game().decisions.capacity() < kMaxKeyDecisions);
    CHECK(continuous.game().scores.capacity() < kMaxScoreRows);
    const auto* first_decision = continuous.game().decisions.data();
    const auto* first_score = continuous.game().scores.data();
    const auto decision_capacity = continuous.game().decisions.capacity();
    const auto score_capacity = continuous.game().scores.capacity();
    REQUIRE(continuous.complete_key_decision(1, {}));
    REQUIRE(
        continuous.set_score_snapshot({1703, DynastyId(static_cast<std::uint32_t>(kMaxScoreRows - 1)), 42}));
    CHECK(continuous.game().decisions.data() == first_decision);
    CHECK(continuous.game().scores.data() == first_score);
    CHECK(continuous.game().decisions.capacity() == decision_capacity);
    CHECK(continuous.game().scores.capacity() == score_capacity);
    fill_histories(continuous, 17, 137);

    const auto checkpoint = pat::test::state_bytes(continuous);
    auto loaded = pat::test::load_state(checkpoint);
    REQUIRE(loaded.has_value());
    auto& resumed = loaded.value();
    CHECK(resumed.game() == continuous.game());
    CHECK(resumed.compute_hash() == continuous.compute_hash());
    CHECK(pat::test::state_bytes(resumed) == checkpoint);
    check_history_capacity(resumed);

    fill_histories(continuous, kMaxKeyDecisions, kMaxScoreRows);
    fill_histories(resumed, kMaxKeyDecisions, kMaxScoreRows);
    replace_at_capacity(continuous);
    replace_at_capacity(resumed);
    CHECK(resumed.game() == continuous.game());
    CHECK(resumed.compute_hash() == continuous.compute_hash());
    CHECK(pat::test::state_bytes(resumed) == pat::test::state_bytes(continuous));
}
