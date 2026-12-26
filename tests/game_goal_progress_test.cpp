#include "pat/sim/game/goal_progress.hpp"
#include "pat/sim/save.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;

namespace {

constexpr DynastyId kRival(0);
constexpr DynastyId kPlayer(1);

constexpr Date jan1(int year) {
    return Date::from_ymd(year, 1, 1);
}

struct Fixture {
    World world;
    CharacterId rival_head;
    CharacterId player_head;

    explicit Fixture(Goal kind, Date start = jan1(1703)) : world(start, 7) {
        REQUIRE(world.enable_dynasty_mode());
        REQUIRE(world.create_dynasty(pat::core::StringId(1)) == kRival);
        REQUIRE(world.create_dynasty(pat::core::StringId(2)) == kPlayer);
        rival_head = member(kRival);
        player_head = member(kPlayer);
        REQUIRE(world.set_dynasty_head(kRival, rival_head));
        REQUIRE(world.set_dynasty_head(kPlayer, player_head));
        pat::test::start_game(world, kPlayer, kind);
    }

    CharacterId member(DynastyId house) {
        CharacterInit init;
        init.dynasty = house;
        init.birth_date = jan1(1675);
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }

    void advance_to(Date date) {
        while (world.today() < date) {
            (void)world.advance_day();
        }
    }

    crisis::Realm realm(DynastyId house, Date since) const {
        crisis::Realm row;
        row.enabled = 1;
        row.throne_house = house;
        row.line_house = house;
        row.emperor = house == kPlayer ? player_head : rival_head;
        row.reign_start = since;
        row.phase = 1;
        row.max_phase = 1;
        row.stability_x100 = 5500;
        return row;
    }

    court::OfficeId appoint(court::OfficeTypeId type, std::uint32_t seat, CharacterId holder, Date since) {
        court::Office office;
        office.type = type;
        office.locus = seat;
        office.holder = holder;
        office.since = since;
        const auto id = world.add_court_office(office);
        REQUIRE(id.has_value());
        return *id;
    }

    void scores(std::int16_t year, std::int32_t player, std::int32_t rival) {
        REQUIRE(world.set_score_snapshot({year, kPlayer, player}));
        REQUIRE(world.set_score_snapshot({year, kRival, rival}));
    }

    GoalProgress read_goal(const GoalRules& rules = {}) const {
        const auto* row = world.find_goal(kPrimarySlot);
        REQUIRE(row != nullptr);
        return evaluate_goal(world, rules, *row);
    }
};

void check_ppm(const GoalProgress& progress, std::uint32_t ppm) {
    CHECK(progress.row.progress_ppm == ppm);
    CHECK(progress.breakdown.root().unit == economy::Unit::Ppm);
    CHECK(progress.breakdown.total() == ppm);
    CHECK(progress.breakdown.children_sum(economy::kRootNode) == ppm);
    CHECK(progress.breakdown.is_consistent());
}

}  // namespace

TEST_CASE("game goal progress: survive resolves using the realm at the deadline") {
    Fixture fixture(Goal::Survive, jan1(1722));
    fixture.advance_to(jan1(1723));
    auto realm = fixture.realm(kRival, jan1(1703));
    auto expected = GoalState::Done;
    std::uint32_t ppm = kMaxGoalProgressPpm;
    SUBCASE("the phase and stability exactly meet the thresholds") {}
    SUBCASE("stability falls a hundredth short") {
        realm.stability_x100 = 5499;
        expected = GoalState::Failed;
        ppm = 666'666;
    }
    SUBCASE("the unlawful house holds the throne") {
        realm.line_house = kPlayer;
        expected = GoalState::Failed;
        ppm = 666'666;
    }
    SUBCASE("the realm is absent") {
        realm = {};
        expected = GoalState::Failed;
        ppm = 0;
    }
    REQUIRE(fixture.world.set_crisis_realm(realm));
    const auto progress = fixture.read_goal();
    check_ppm(progress, ppm);
    CHECK(progress.row.state == expected);
    CHECK(progress.row.resolved == jan1(1723));
    CHECK(fixture.world.find_goal(kPrimarySlot)->state == GoalState::Active);
    REQUIRE(fixture.world.set_goal(progress.row));
    fixture.advance_to(jan1(1724));
    const auto recorded = fixture.read_goal();
    check_ppm(recorded, ppm);
    CHECK(recorded.row == progress.row);
}

TEST_CASE("game goal progress: survive explains partial progress with configured conditions") {
    Fixture fixture(Goal::Survive);
    auto realm = fixture.realm(kRival, jan1(1703));
    realm.line_house = kPlayer;
    realm.phase = 2;
    realm.max_phase = 2;
    REQUIRE(fixture.world.set_crisis_realm(realm));
    GoalRules rules;
    rules.survive_deadline = jan1(1703) + 10;
    rules.max_phase = 2;
    rules.min_stability = 56;
    rules.lawful_line = false;
    fixture.advance_to(jan1(1703) + 5);
    const auto progress = fixture.read_goal(rules);
    check_ppm(progress, 333'333);
    CHECK(progress.row.state == GoalState::Active);
    REQUIRE(progress.breakdown.size() == 5);
    CHECK(progress.breakdown.node(1).code == goal_term::kSurviveTime);
    CHECK(progress.breakdown.node(1).value == 500'000);
    CHECK(progress.breakdown.node(2).code == goal_term::kPhase);
    CHECK(progress.breakdown.node(2).value == 0);
    CHECK(progress.breakdown.node(3).code == goal_term::kStability);
    CHECK(progress.breakdown.node(3).value == -166'667);
    CHECK(progress.breakdown.node(4).code == goal_term::kLawfulLine);
    CHECK(progress.breakdown.node(4).value == 0);
    rules.min_stability = 55;
    fixture.advance_to(rules.survive_deadline);
    CHECK(fixture.read_goal(rules).row.state == GoalState::Done);
}

TEST_CASE("game goal progress: only one current appointment can supply the office tenure") {
    Fixture fixture(Goal::Office);
    const auto original = fixture.appoint(8, 0, fixture.player_head, jan1(1702));
    const Date replacement_start = Date::from_ymd(1703, 7, 1);
    fixture.advance_to(replacement_start);
    auto progress = fixture.read_goal();
    check_ppm(progress, 500'000);
    CHECK(progress.row.hold_since == jan1(1703));
    REQUIRE(fixture.world.set_goal(progress.row));

    const auto replacement = fixture.member(kPlayer);
    (void)fixture.appoint(8, 1, replacement, replacement_start);
    REQUIRE(fixture.world.remove_court_office(original));
    fixture.advance_to(jan1(1704));
    progress = fixture.read_goal();
    check_ppm(progress, 500'000);
    CHECK(progress.row.hold_since == replacement_start);
    CHECK(progress.row.state == GoalState::Active);

    fixture.advance_to(Date::from_ymd(1704, 7, 1));
    progress = fixture.read_goal();
    check_ppm(progress, kMaxGoalProgressPpm);
    CHECK(progress.row.state == GoalState::Done);
    CHECK(progress.row.resolved == fixture.world.today());
}

TEST_CASE("game goal progress: office filters actual holders and uses configured calendar months") {
    const Date start = Date::from_ymd(1703, 1, 31);
    Fixture fixture(Goal::Office, start);
    const auto holder = fixture.member(kPlayer);
    (void)fixture.appoint(12, 0, holder, start);
    (void)fixture.appoint(8, 0, fixture.rival_head, start);
    check_ppm(fixture.read_goal(), 0);

    GoalRules custom;
    custom.offices = {12};
    custom.office_months = 1;
    fixture.advance_to(Date::from_ymd(1703, 2, 27));
    CHECK(fixture.read_goal(custom).row.state == GoalState::Active);
    fixture.advance_to(Date::from_ymd(1703, 2, 28));
    const auto completed = fixture.read_goal(custom);
    check_ppm(completed, kMaxGoalProgressPpm);
    CHECK(completed.row.state == GoalState::Done);

    (void)fixture.appoint(13, 0, holder, start);
    CHECK(fixture.read_goal().row.hold_since == start);
    REQUIRE(fixture.world.die(holder, CauseOfDeath::Illness));
    const auto vacant = fixture.read_goal();
    check_ppm(vacant, 0);
    CHECK(vacant.row.hold_since == kNoDate);
    CHECK(vacant.row.state == GoalState::Active);
}

TEST_CASE("game goal progress: score ranks persisted snapshots and requires consecutive years") {
    Fixture fixture(Goal::Score, jan1(1712));
    fixture.scores(1712, 100, 50);
    check_ppm(fixture.read_goal(), 500'000);
    CHECK(fixture.read_goal().row.streak == 0);
    fixture.advance_to(jan1(1713));
    fixture.scores(1713, 100, 100);
    auto progress = fixture.read_goal();
    check_ppm(progress, 500'000);
    CHECK(progress.row.streak == 0);

    fixture.advance_to(jan1(1714));
    fixture.scores(1714, 110, 100);
    progress = fixture.read_goal();
    CHECK(progress.row.streak == 1);
    check_ppm(progress, 500'000);
    REQUIRE(fixture.world.set_goal(progress.row));
    const auto repeated = fixture.read_goal();
    CHECK(repeated.row == progress.row);
    CHECK(repeated.breakdown == progress.breakdown);
    fixture.advance_to(Date::from_ymd(1714, 2, 1));
    CHECK(fixture.read_goal().row == progress.row);

    fixture.advance_to(jan1(1715));
    CHECK(fixture.read_goal().row.streak == 0);
    fixture.advance_to(jan1(1716));
    fixture.scores(1716, 90, 50);
    progress = fixture.read_goal();
    CHECK(progress.row.streak == 1);
    REQUIRE(fixture.world.set_goal(progress.row));
    const auto loaded = deserialize_save(serialize_save(fixture.world, {}));
    REQUIRE(loaded.has_value());
    const auto& restored_world = loaded.value().world;
    REQUIRE(restored_world.find_goal(kPrimarySlot) != nullptr);
    const auto restored = evaluate_goal(restored_world, GoalRules{}, *restored_world.find_goal(kPrimarySlot));
    CHECK(restored.row == progress.row);
    CHECK(restored.breakdown == progress.breakdown);

    fixture.advance_to(jan1(1717));
    fixture.scores(1717, 90, 50);
    progress = fixture.read_goal();
    check_ppm(progress, kMaxGoalProgressPpm);
    CHECK(progress.row.streak == 2);
    CHECK(progress.row.state == GoalState::Done);
    CHECK(progress.row.resolved == jan1(1717));
}

TEST_CASE("game goal progress: score applies the selected date and configured rank and streak") {
    Fixture fixture(Goal::Score, jan1(1713));
    fixture.scores(1713, 60, 100);
    check_ppm(fixture.read_goal(), 300'000);
    fixture.advance_to(Date::from_ymd(1713, 2, 1));
    auto chosen = *fixture.world.find_goal(kPrimarySlot);
    chosen.chosen = fixture.world.today();
    REQUIRE(fixture.world.set_goal(chosen));

    GoalRules rules;
    rules.score_rank = 2;
    rules.score_snapshots = 1;
    rules.score_not_before = 1714;
    check_ppm(fixture.read_goal(rules), 0);
    fixture.advance_to(jan1(1714));
    fixture.scores(1714, 60, 100);
    const auto progress = fixture.read_goal(rules);
    check_ppm(progress, kMaxGoalProgressPpm);
    CHECK(progress.row.streak == 1);
    CHECK(progress.row.state == GoalState::Done);
}

TEST_CASE("game goal progress: throne counts the current reign from selection") {
    Fixture fixture(Goal::Throne);
    auto realm = fixture.realm(kRival, jan1(1702));
    REQUIRE(fixture.world.set_crisis_realm(realm));
    CHECK(fixture.read_goal().row.hold_since == kNoDate);
    realm = fixture.realm(kPlayer, jan1(1702));
    REQUIRE(fixture.world.set_crisis_realm(realm));
    const Date june = Date::from_ymd(1703, 6, 1);
    fixture.advance_to(june);
    auto progress = fixture.read_goal();
    check_ppm(progress, 833'333);
    CHECK(progress.row.hold_since == jan1(1703));
    CHECK(progress.row.state == GoalState::Active);

    SUBCASE("the same reign reaches six months") {
        fixture.advance_to(Date::from_ymd(1703, 7, 1));
        progress = fixture.read_goal();
        check_ppm(progress, kMaxGoalProgressPpm);
        CHECK(progress.row.state == GoalState::Done);
    }
    SUBCASE("a new reign starts within the same house") {
        realm.emperor = fixture.member(kPlayer);
        realm.reign_start = june;
        REQUIRE(fixture.world.set_crisis_realm(realm));
        fixture.advance_to(Date::from_ymd(1703, 8, 1));
        GoalRules rules;
        rules.throne_months = 2;
        progress = fixture.read_goal(rules);
        check_ppm(progress, kMaxGoalProgressPpm);
        CHECK(progress.row.hold_since == june);
        CHECK(progress.row.state == GoalState::Done);
    }
}

TEST_CASE("game goal progress: sandbox stays active with zero progress") {
    Fixture fixture(Goal::Sandbox, jan1(1780));
    const auto progress = fixture.read_goal();
    check_ppm(progress, 0);
    CHECK(progress.row.state == GoalState::Active);
    CHECK(progress.row.resolved == kNoDate);
}
