#include "pat/game/final_summary.hpp"
#include "pat/sim/command.hpp"
#include "pat/sim/events/character_effects.hpp"
#include "pat/sim/events/event_set.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>

#include "world_fixture.hpp"

namespace {

using namespace pat::sim;
using namespace pat::sim::game;
using pat::game::build_final_summary;
using pat::game::DecisionDelta;
using pat::game::FinalFact;
using pat::game::FinalFactKind;
using pat::game::FinalHead;

constexpr auto kStart = Date::from_ymd(1703, 1, 1);

CharacterId create_person(World& world, DynastyId dynasty, Date birth, CharacterId father = {}) {
    CharacterInit init;
    init.dynasty = dynasty;
    init.birth_date = birth;
    init.father = father;
    const auto person = world.create_character(init);
    REQUIRE(person.valid());
    return person;
}

struct Fixture {
    World world{kStart, 7};
    DynastyId player;
    CharacterId head;

    Fixture() {
        REQUIRE(world.enable_dynasty_mode());
        player = world.create_dynasty(pat::core::StringId(1));
        head = create_person(world, player, Date::from_ymd(1680, 1, 1));
        REQUIRE(world.set_dynasty_head(player, head));
        pat::test::start_game(world, player);
    }
};

KeyDecision decision(Date date, CommandType type, CharacterId target) {
    KeyDecision decision;
    decision.date = date;
    decision.after_due = date + 1;
    decision.tag = static_cast<std::uint16_t>(type);
    decision.arg = target.value();
    return decision;
}

}  // namespace

TEST_CASE("final summary: an observer has no player, score or timeline") {
    const World world(kStart, 7);
    const auto summary = build_final_summary(world, GameRules{});
    CHECK(summary.status == GameStatus::None);
    CHECK_FALSE(summary.player.valid());
    CHECK(summary.score.empty());
    CHECK(summary.rank == 0);
    CHECK(summary.chronicle.empty());
    CHECK(summary.decisions.empty());
}

TEST_CASE("final summary: score and top three rival series use the scored roster") {
    Fixture fixture;
    auto& world = fixture.world;
    world.add_honor(fixture.player, 200);
    std::array<DynastyId, 4> rivals;
    for (std::size_t i = 0; i < rivals.size(); ++i) {
        rivals[i] = world.create_dynasty({});
        world.add_honor(rivals[i], 500 - static_cast<std::int32_t>(i) * 100);
        REQUIRE(world.set_score_snapshot({1703, rivals[i], static_cast<std::int32_t>(i)}));
    }
    const auto untracked = world.create_dynasty({});
    world.add_honor(untracked, 1000);
    REQUIRE(world.set_score_snapshot({1703, fixture.player, 900}));

    const auto last = Date::from_ymd(1704, 1, 1);
    while (world.today() < last) {
        (void)world.advance_day();
    }
    REQUIRE(world.set_score_snapshot({1704, fixture.player, 100}));
    REQUIRE(world.set_score_snapshot({1704, rivals[0], 300}));

    GoalRow secondary;
    secondary.slot = kSecondarySlot;
    secondary.goal = Goal::Office;
    secondary.chosen = kStart;
    secondary.state = GoalState::Failed;
    secondary.resolved = last;
    REQUIRE(world.set_goal(secondary));
    REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, last));

    const auto hash = world.compute_hash();
    const GameRules rules;
    const auto summary = build_final_summary(world, rules);
    CHECK(world.compute_hash() == hash);
    CHECK(summary == build_final_summary(world, rules, rivals, SuccessionRules::defaults()));
    CHECK(summary.status == GameStatus::TimeUp);
    CHECK(summary.reason == EndReason::TimeUp);
    CHECK(summary.start_date == kStart);
    CHECK(summary.end_date == last);
    CHECK(summary.years_played == 1);
    CHECK(summary.player == fixture.player);
    CHECK(summary.score == dynasty_score(world, rules, fixture.player));
    CHECK(summary.score.root().code == term::kScore);
    CHECK(summary.rank == 3);
    CHECK(summary.scored_houses == 5);
    REQUIRE(summary.score_history.size() == 4);
    CHECK(summary.score_history[0].dynasty == fixture.player);
    REQUIRE(summary.score_history[0].snapshots.size() == 2);
    CHECK(summary.score_history[0].snapshots[0] == ScoreRow{1703, fixture.player, 900});
    CHECK(summary.score_history[0].snapshots[1] == ScoreRow{1704, fixture.player, 100});
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(summary.score_history[i + 1].dynasty == rivals[i]);
    }
    REQUIRE(summary.goals.size() == 2);
    CHECK(summary.goals[0].goal == Goal::Survive);
    CHECK(summary.goals[1] == secondary);

    const std::array explicit_roster{rivals[0], rivals[1], rivals[2], rivals[3], untracked};
    const auto explicit_summary =
        build_final_summary(world, rules, explicit_roster, SuccessionRules::defaults());
    CHECK(explicit_summary.rank == 4);
    CHECK(explicit_summary.scored_houses == 6);
    REQUIRE(explicit_summary.score_history.size() == 4);
    CHECK(explicit_summary.score_history[1].dynasty == untracked);
    CHECK(explicit_summary.score_history[1].snapshots.empty());
}

TEST_CASE("final summary: a historical ending excludes later changes and ranks the recorded year") {
    const auto end = Date::from_ymd(1703, 12, 31);
    Fixture fixture;
    auto& world = fixture.world;
    const auto rival = world.create_dynasty({});
    REQUIRE(world.set_score_snapshot({1703, fixture.player, 50}));
    REQUIRE(world.set_score_snapshot({1703, rival, 100}));
    while (world.today() < end - 1) {
        (void)world.advance_day();
    }
    const auto completed =
        world.append_key_decision(decision(world.today(), CommandType::SetHeir, fixture.head));
    REQUIRE(completed.outcome == DecisionOutcome::Stored);

    (void)world.advance_day();
    REQUIRE(world.complete_key_decision(completed.seq, {.score = 10}));
    const auto pending = world.append_key_decision(decision(end, CommandType::Tonsure, fixture.head));
    REQUIRE(pending.outcome == DecisionOutcome::Stored);
    REQUIRE(world.record_chronicle_note(fixture.player, fixture.head, {}, 17));
    REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, end));

    (void)world.advance_day();
    const auto late_head = create_person(world, fixture.player, world.today(), fixture.head);
    REQUIRE(world.set_dynasty_head(fixture.player, late_head));
    REQUIRE(world.record_chronicle_note(fixture.player, late_head, {}, 18));
    REQUIRE(world.complete_key_decision(pending.seq, {.score = 20}));
    REQUIRE(world.append_key_decision(decision(world.today(), CommandType::SetHeir, late_head)).outcome ==
            DecisionOutcome::Stored);
    world.add_honor(fixture.player, 2000);
    const auto late_rival = world.create_dynasty({});
    REQUIRE(world.set_score_snapshot({1704, fixture.player, 300}));
    REQUIRE(world.set_score_snapshot({1704, rival, 20}));
    REQUIRE(world.set_score_snapshot({1704, late_rival, 500}));

    const GameRules rules;
    const auto summary = build_final_summary(world, rules);
    const std::array roster{rival, late_rival};
    CHECK(summary == build_final_summary(world, rules, roster, SuccessionRules::defaults()));
    CHECK(summary.end_date == end);
    REQUIRE(summary.heads.size() == 1);
    CHECK(summary.heads.front().person == fixture.head);
    CHECK(std::ranges::all_of(summary.chronicle,
                              [end](const FinalFact& fact) { return fact.entry.date <= end; }));
    CHECK(std::ranges::count(summary.chronicle, FinalFactKind::GameEnd, &FinalFact::kind) == 1);
    CHECK(std::ranges::any_of(summary.chronicle, [end](const FinalFact& fact) {
        return fact.entry.date == end && fact.entry.param == 17;
    }));
    REQUIRE(summary.decisions.size() == 2);
    CHECK(summary.decisions[0].entry.seq == completed.seq);
    CHECK(summary.decisions[0].delta.has_value());
    CHECK(summary.decisions[1].entry.seq == pending.seq);
    CHECK(summary.decisions[1].entry.flags == 0);
    CHECK(summary.decisions[1].entry.after == DecisionSnapshot{});
    CHECK_FALSE(summary.decisions[1].delta.has_value());
    CHECK(summary.ranking_date == kStart);
    CHECK(summary.rank == 2);
    CHECK(summary.scored_houses == 2);
    REQUIRE(summary.score_history.size() == 2);
    CHECK(summary.score_history[0].dynasty == fixture.player);
    CHECK(summary.score_history[1].dynasty == rival);
    for (const auto& series : summary.score_history) {
        REQUIRE(series.snapshots.size() == 1);
        CHECK(series.snapshots.front().year == 1703);
    }
    CHECK(summary.score == dynasty_score(world, rules, fixture.player));
}

TEST_CASE("final summary: decisions suppress matching facts and carry completed deltas") {
    Fixture fixture;
    auto& world = fixture.world;
    const auto first = create_person(world, fixture.player, Date::from_ymd(1690, 1, 1));
    const auto other = create_person(world, fixture.player, Date::from_ymd(1692, 1, 1));

    constexpr auto kDesignated = 215;
    constexpr auto kDisowned = 216;
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, kDesignated));
    REQUIRE(world.record_chronicle_note(fixture.player, other, fixture.head, kDesignated));
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, kDisowned));
    REQUIRE(world.record_chronicle_note(fixture.player, other, fixture.head, kDesignated));

    auto designate = decision(kStart, CommandType::SetHeir, first);
    designate.before = {.score = 300,
                        .treasury_rub = std::numeric_limits<std::int32_t>::min(),
                        .honor = -30,
                        .prestige = 20,
                        .members = 5,
                        .offices = 3};
    const auto saved = world.append_key_decision(designate);
    REQUIRE(saved.outcome == DecisionOutcome::Stored);
    REQUIRE(world.append_key_decision(decision(kStart, CommandType::Tonsure, other)).outcome ==
            DecisionOutcome::Stored);

    (void)world.advance_day();
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, kDesignated));
    DecisionSnapshot after{.score = 290,
                           .treasury_rub = std::numeric_limits<std::int32_t>::max(),
                           .honor = 90,
                           .prestige = 15,
                           .members = 7,
                           .offices = 1};
    REQUIRE(world.complete_key_decision(saved.seq, after));
    REQUIRE(world.append_key_decision(decision(kStart + 1, CommandType::Disown, other)).outcome ==
            DecisionOutcome::Stored);

    const auto summary = build_final_summary(world, GameRules{});
    REQUIRE(summary.chronicle.size() == 4);
    CHECK(summary.chronicle[1].entry ==
          ChronicleEntry{kStart, ChronicleKind::Note, other, fixture.head, kDesignated});
    CHECK(summary.chronicle[2].entry ==
          ChronicleEntry{kStart, ChronicleKind::Note, first, fixture.head, kDisowned});
    CHECK(summary.chronicle[3].entry ==
          ChronicleEntry{kStart + 1, ChronicleKind::Note, first, fixture.head, kDesignated});
    REQUIRE(summary.decisions.size() == 3);
    CHECK(summary.decisions[0].entry.seq == saved.seq);
    CHECK(summary.decisions[1].entry.seq == saved.seq + 1);
    CHECK(summary.decisions[2].entry.date == kStart + 1);
    REQUIRE(summary.decisions[0].delta.has_value());
    CHECK(*summary.decisions[0].delta == DecisionDelta{-10, 4'294'967'295LL, 120, -5, 2, -2, std::nullopt});
    CHECK_FALSE(summary.decisions[1].delta.has_value());
    CHECK_FALSE(summary.decisions[2].delta.has_value());
}

TEST_CASE("final summary: favor deltas distinguish a measured zero from a missing sample") {
    Fixture fixture;
    auto& world = fixture.world;
    struct FavorCase {
        std::uint16_t before;
        std::uint16_t after;
        std::optional<std::int32_t> expected;
    };
    constexpr std::array samples{
        FavorCase{0, 0, 0},
        FavorCase{5'000, 0, -5'000},
        FavorCase{kUnknownDecisionFavor, 0, std::nullopt},
        FavorCase{0, kUnknownDecisionFavor, std::nullopt},
    };
    std::array<std::uint32_t, samples.size()> sequences{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        auto row = decision(kStart, CommandType::SetHeir, fixture.head);
        row.before.favor_x100 = samples[i].before;
        const auto saved = world.append_key_decision(row);
        REQUIRE(saved.outcome == DecisionOutcome::Stored);
        sequences[i] = saved.seq;
    }
    (void)world.advance_day();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        DecisionSnapshot after;
        after.favor_x100 = samples[i].after;
        REQUIRE(world.complete_key_decision(sequences[i], after));
    }

    auto loaded = deserialize_save(serialize_save(world));
    REQUIRE(loaded.has_value());
    const auto summary = build_final_summary(loaded.value().world, GameRules{});
    REQUIRE(summary.decisions.size() == samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto& row = summary.decisions[i];
        REQUIRE(row.delta.has_value());
        CHECK(row.entry.before.favor_x100 == samples[i].before);
        CHECK(row.entry.after.favor_x100 == samples[i].after);
        CHECK(row.delta->favor_x100 == samples[i].expected);
    }
}

TEST_CASE("final summary: E11 decisions suppress only the linked next-day chronicle entry after save") {
    Fixture fixture;
    auto& world = fixture.world;
    const auto first = create_person(world, fixture.player, Date::from_ymd(1690, 1, 1));
    const auto other = create_person(world, fixture.player, Date::from_ymd(1692, 1, 1));
    const auto param = events::chronicle_event_param(events::event_key("chronicle.test.decision"));
    const auto different = events::chronicle_event_param(events::event_key("chronicle.test.different"));
    const auto absent_second = events::chronicle_event_param(events::event_key("chronicle.test.one_person"));

    auto linked = decision(kStart, CommandType::ChooseEventOption, first);
    linked.event = 0x1234ABCD8765FEDCULL;
    linked.chronicle_param = param;
    linked.chronicle_second = fixture.head;
    REQUIRE(world.append_key_decision(linked).outcome == DecisionOutcome::Stored);
    auto one_person = linked;
    one_person.chronicle_param = absent_second;
    one_person.chronicle_second = {};
    REQUIRE(world.append_key_decision(one_person).outcome == DecisionOutcome::Stored);
    auto unlinked = decision(kStart, CommandType::ChooseEventOption, first);
    unlinked.event = events::event_key("chronicle.test.unlinked");
    const auto legacy_param = events::chronicle_event_param(unlinked.event);
    REQUIRE(world.append_key_decision(unlinked).outcome == DecisionOutcome::Stored);

    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, param));
    (void)world.advance_day();
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, param));
    REQUIRE(world.record_chronicle_note(fixture.player, other, fixture.head, param));
    REQUIRE(world.record_chronicle_note(fixture.player, first, other, param));
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, different));
    REQUIRE(world.record_chronicle_note(fixture.player, first, {}, absent_second));
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, absent_second));
    REQUIRE(world.record_chronicle_note(fixture.player, first, {}, legacy_param));
    (void)world.advance_day();
    REQUIRE(world.record_chronicle_note(fixture.player, first, fixture.head, param));

    auto loaded = deserialize_save(serialize_save(world));
    REQUIRE(loaded.has_value());
    const auto summary = build_final_summary(loaded.value().world, GameRules{});
    CHECK(summary == build_final_summary(world, GameRules{}));
    REQUIRE(summary.decisions.size() == 3);
    CHECK(summary.decisions[0].entry.event == linked.event);
    CHECK(summary.decisions[0].entry.chronicle_param == param);
    CHECK(summary.decisions[0].entry.chronicle_second == fixture.head);
    const auto contains_note = [&](Date date, CharacterId a, CharacterId b, std::int32_t text) {
        const ChronicleEntry entry{date, ChronicleKind::Note, a, b, text};
        return std::ranges::find(summary.chronicle, entry, &FinalFact::entry) != summary.chronicle.end();
    };
    CHECK_FALSE(contains_note(kStart + 1, first, fixture.head, param));
    CHECK_FALSE(contains_note(kStart + 1, first, {}, absent_second));
    CHECK(contains_note(kStart, first, fixture.head, param));
    CHECK(contains_note(kStart + 2, first, fixture.head, param));
    CHECK(contains_note(kStart + 1, other, fixture.head, param));
    CHECK(contains_note(kStart + 1, first, other, param));
    CHECK(contains_note(kStart + 1, first, fixture.head, different));
    CHECK(contains_note(kStart + 1, first, fixture.head, absent_second));
    CHECK(contains_note(kStart + 1, first, {}, legacy_param));
}

TEST_CASE("final summary: marriage answers suppress facts for their own result") {
    Fixture fixture;
    auto& world = fixture.world;
    const auto groom = fixture.head;
    const auto bride = create_person(world, fixture.player, Date::from_ymd(1690, 1, 1));
    auto answer = decision(kStart, CommandType::RespondMarriage, groom);

    SUBCASE("acceptance") {
        answer.option = static_cast<std::uint8_t>(family::NegotiationResult::Accepted);
    }
    SUBCASE("refusal") {
        answer.option = static_cast<std::uint8_t>(family::NegotiationResult::Refused);
    }

    constexpr std::int32_t kAcceptedNote = 202;
    constexpr std::int32_t kRefusedNote = 203;
    constexpr std::int32_t kBetrothedNote = 204;
    REQUIRE(world.append_key_decision(answer).outcome == DecisionOutcome::Stored);
    REQUIRE(world.record_chronicle_note(fixture.player, groom, bride, kAcceptedNote));
    REQUIRE(world.record_chronicle_note(fixture.player, groom, bride, kRefusedNote));
    REQUIRE(world.record_chronicle_note(fixture.player, groom, bride, kBetrothedNote));

    const auto summary = build_final_summary(world, GameRules{});
    const auto contains_note = [&](std::int32_t text) {
        const ChronicleEntry entry{kStart, ChronicleKind::Note, groom, bride, text};
        return std::ranges::find(summary.chronicle, entry, &FinalFact::entry) != summary.chronicle.end();
    };
    const bool accepted = answer.option == static_cast<std::uint8_t>(family::NegotiationResult::Accepted);
    CHECK(contains_note(kAcceptedNote) == !accepted);
    CHECK(contains_note(kRefusedNote) == accepted);
    CHECK(contains_note(kBetrothedNote) == !accepted);
}

TEST_CASE("final summary: important facts survive the cap and retain chronological order") {
    Fixture fixture;
    auto& world = fixture.world;
    (void)world.advance_day();
    const auto child = create_person(world, fixture.player, world.today(), fixture.head);
    (void)world.advance_day();
    REQUIRE(world.die(fixture.head, CauseOfDeath::Illness));
    REQUIRE(world.set_dynasty_head(fixture.player, child));
    for (std::int32_t note = 0; note < 35; ++note) {
        (void)world.advance_day();
        REQUIRE(world.record_chronicle_note(fixture.player, child, {}, note));
    }
    REQUIRE(world.end_game(GameStatus::TimeUp, EndReason::TimeUp, world.today()));

    const auto summary = build_final_summary(world, GameRules{});
    REQUIRE(summary.heads.size() == 2);
    CHECK(summary.heads[0] == FinalHead{fixture.head, kStart, 1});
    CHECK(summary.heads[1] == FinalHead{child, kStart + 2, 2});
    REQUIRE(summary.chronicle.size() == pat::game::kMaxFinalChronicleFacts);
    CHECK(
        std::ranges::is_sorted(summary.chronicle, {}, [](const FinalFact& fact) { return fact.entry.date; }));
    CHECK(std::ranges::any_of(summary.chronicle, [](const FinalFact& fact) {
        return fact.kind == FinalFactKind::HeirBirth && fact.entry.date == kStart + 1;
    }));
    CHECK(std::ranges::any_of(summary.chronicle, [](const FinalFact& fact) {
        return fact.kind == FinalFactKind::HeadDeath && fact.entry.date == kStart + 2;
    }));
    CHECK(std::ranges::count(summary.chronicle, FinalFactKind::GameEnd, &FinalFact::kind) == 1);
}
