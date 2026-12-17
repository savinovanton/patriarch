#include "pat/sim/economy/loans.hpp"
#include "pat/sim/economy/rules.hpp"
#include "pat/sim/game/score.hpp"
#include "pat/sim/world.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

#include "world_fixture.hpp"

using namespace pat::sim;
using namespace pat::sim::game;
using pat::core::Fixed32;
using pat::core::StringId;

namespace {

struct ScoreFixture {
    World world{Date::from_ymd(1703, 1, 1), 7};
    DynastyId house;
    DynastyId rival;
    CharacterId head;
    CharacterId other_head;

    ScoreFixture() {
        REQUIRE(world.enable_dynasty_mode());
        house = world.create_dynasty(StringId(1));
        rival = world.create_dynasty(StringId(2));
        head = person(house);
        other_head = person(rival);
        REQUIRE(world.set_dynasty_head(house, head));
        REQUIRE(world.set_dynasty_head(rival, other_head));
    }

    CharacterId person(DynastyId dynasty, CharacterId father = {}) {
        CharacterInit init;
        init.dynasty = dynasty;
        init.birth_date = Date::from_ymd(father.valid() ? 1690 : 1660, 1, 1);
        init.father = father;
        const auto id = world.create_character(init);
        REQUIRE(id.valid());
        return id;
    }
};

std::int64_t value(const economy::Breakdown& score, std::uint16_t code) {
    const auto node = score.find(code);
    REQUIRE(node != economy::kNoNode);
    return score.node(node).value;
}

void check_score(const economy::Breakdown& score, std::int64_t expected) {
    CHECK(score.total() == expected);
    CHECK(score.root().code == term::kScore);
    CHECK(score.root().unit == economy::Unit::Score);
    CHECK(score.is_consistent());
    CHECK_FALSE(score.truncated());
}

}  // namespace

TEST_CASE("game score: missing domains and invalid houses have explicit terms") {
    ScoreFixture f;
    const auto province = f.world.create_province(StringId(3), f.house, Fixed32::from_int(1));
    f.world.set_province_development(province, 5);
    const GameRules rules;
    const auto score = dynasty_score(f.world, rules, f.house);
    check_score(score, 20);  // neutral prestige and one living member
    CHECK(value(score, term::kWealth) == 0);
    CHECK(value(score, term::kOffices) == 10);
    CHECK(value(score, term::kDescendants) == 10);
    CHECK(value(score, term::kFaith) == 0);
    for (const auto invalid : {DynastyId{}, DynastyId(1000)}) {
        const auto empty = dynasty_score(f.world, rules, invalid);
        check_score(empty, 0);
        CHECK(empty.size() == 8);
    }
}

TEST_CASE("game score: money development standing offices and influence use domain units") {
    ScoreFixture f;
    REQUIRE(f.world.enable_economy());
    REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(f.house), 2'999'999));
    const auto own = f.world.create_province(StringId(3), f.house, Fixed32::from_int(1));
    const auto foreign = f.world.create_province(StringId(4), f.rival, Fixed32::from_int(1));
    f.world.set_province_development(own, 3);
    f.world.set_province_development(foreign, 10);
    f.world.add_honor(f.house, 29);
    f.world.add_prestige(f.house, Fixed32::from_ratio(49, 10), kStandingReasonUnspecified);
    (void)f.world.add_influence(f.house, 12345, InfluenceReason::Scenario);
    court::Office office;
    office.type = 1;
    office.holder = f.head;
    office.since = f.world.today();
    REQUIRE(f.world.add_court_office(office).has_value());
    const auto before = f.world.compute_hash();
    const auto score = dynasty_score(f.world, GameRules{}, f.house);
    CHECK(value(score, term::kWealth) == 359);
    CHECK(value(score, term::kOffices) == 32);
    CHECK(value(score, term::kInfluence) == 123);
    check_score(score, 524);
    CHECK(dynasty_score(f.world, GameRules{}, f.house) == score);
    CHECK(f.world.compute_hash() == before);

    SUBCASE("taking a loan adds equal money and principal, leaving net wealth unchanged") {
        REQUIRE(f.world.set_initial_treasury(economy::AccountRef::crown(), 1'000'000));
        auto rules = economy::EconomyRules::defaults();
        rules.loans.base_limit_kop = 1'000'000;
        rules.loans.max_loans_per_dynasty = 3;
        REQUIRE(f.world.take_loan(f.house, 100'000, rules.loans).has_value());
        CHECK(economy::dynasty_debt(f.world, f.house) == 100'000);
        CHECK(dynasty_score(f.world, GameRules{}, f.house) == score);
    }
}

TEST_CASE("game score: living descendants and lawful heirs follow succession rules") {
    ScoreFixture f;
    const auto child = f.person(f.house, f.head);
    check_score(dynasty_score(f.world, GameRules{}, f.house), 50);
    CHECK(value(dynasty_score(f.world, GameRules{}, f.house), term::kDescendants) == 40);
    REQUIRE(f.world.die(child, CauseOfDeath::Illness));
    check_score(dynasty_score(f.world, GameRules{}, f.house), 20);
}

TEST_CASE("game score: scenario succession policy controls the heir bonus") {
    ScoreFixture f;
    CharacterInit init;
    init.dynasty = f.house;
    init.birth_date = Date::from_ymd(1690, 1, 1);
    init.sex = Sex::Female;
    init.father = f.head;
    REQUIRE(f.world.create_character(init).valid());
    auto succession = SuccessionRules::defaults();
    succession.female_succession = FemaleSuccession::Never;
    check_score(dynasty_score(f.world, GameRules{}, f.house, succession), 30);
    succession.female_succession = FemaleSuccession::Always;
    check_score(dynasty_score(f.world, GameRules{}, f.house, succession), 50);
    const std::array houses{f.house};
    CHECK(dynasty_ranking(f.world, GameRules{}, houses, 1703, succession)[0].score == 50);
}

TEST_CASE("game score: every paid change truncates its own step toward zero") {
    ScoreFixture f;
    f.world.add_honor(f.house, 10);
    pat::test::start_game(f.world, f.house);
    REQUIRE(f.world.note_goal_change(f.world.today(), true));
    REQUIRE(f.world.note_goal_change(f.world.today(), true));
    const auto score = dynasty_score(f.world, GameRules{}, f.house);
    check_score(score, 16);  // 21 -> 18 -> 16, rather than a single rounded power
    CHECK(value(score, term::kChanges) == -5);
}

TEST_CASE("game score: completed goals and paid changes belong only to the player") {
    ScoreFixture f;
    pat::test::start_game(f.world, f.house);
    auto primary = *f.world.find_goal(kPrimarySlot);
    primary.state = GoalState::Done;
    primary.resolved = f.world.today();
    REQUIRE(f.world.set_goal(primary));
    GoalRow secondary;
    secondary.slot = kSecondarySlot;
    secondary.goal = Goal::Throne;
    secondary.chosen = f.world.today();
    secondary.state = GoalState::Done;
    secondary.resolved = f.world.today();
    REQUIRE(f.world.set_goal(secondary));
    GameRules rules;
    rules.bonus[static_cast<std::size_t>(Goal::Throne)] = 1001;
    check_score(dynasty_score(f.world, rules, f.house), 920);
    REQUIRE(f.world.note_goal_change(f.world.today(), true));
    REQUIRE(f.world.note_goal_change(f.world.today(), true));
    const auto score = dynasty_score(f.world, rules, f.house);
    check_score(score, 745);  // 920 * .9 -> 828; 828 * .9 -> 745
    CHECK(value(score, term::kBonuses) == 900);
    CHECK(value(score, term::kChanges) == -175);
    CHECK(score.node(score.find(term::kChanges)).factor_permille == 810);
    check_score(dynasty_score(f.world, rules, f.rival), 20);

    SUBCASE("failed and active goals give no bonus") {
        primary.state = GoalState::Failed;
        REQUIRE(f.world.set_goal(primary));
        secondary.state = GoalState::Active;
        secondary.resolved = kNoDate;
        REQUIRE(f.world.set_goal(secondary));
        check_score(dynasty_score(f.world, rules, f.house), 16);
    }
    SUBCASE("zero multiplier and many changes keep exact additive explanations") {
        rules.change_factor_pm = 0;
        for (int i = 0; i < 253; ++i) {
            REQUIRE(f.world.note_goal_change(f.world.today(), true));
        }
        check_score(dynasty_score(f.world, rules, f.house), 0);
    }
}

TEST_CASE("game score: final clamps preserve negative terms and large intermediate totals") {
    ScoreFixture f;
    REQUIRE(f.world.enable_economy());
    SUBCASE("negative money and honor") {
        REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(f.house), -1'000'000));
        f.world.add_honor(f.house, -55);
        const auto score = dynasty_score(f.world, GameRules{}, f.house);
        check_score(score, 0);
        CHECK(value(score, term::kWealth) == -100);
        CHECK(value(score, term::kOffices) == 5);
        CHECK(value(score, term::kClamp) == 85);
    }
    SUBCASE("large treasury saturates only after goal changes") {
        REQUIRE(f.world.set_initial_treasury(economy::AccountRef::of(f.house), economy::kMaxTreasuryKop));
        GameRules rules;
        rules.wealth_rubles = 1;
        auto score = dynasty_score(f.world, rules, f.house);
        check_score(score, std::numeric_limits<std::int32_t>::max());
        CHECK(value(score, term::kWealth) == 10'000'000'000'000);
        pat::test::start_game(f.world, f.house);
        REQUIRE(f.world.note_goal_change(f.world.today(), true));
        rules.change_factor_pm = 0;
        score = dynasty_score(f.world, rules, f.house);
        check_score(score, 0);
        CHECK(score.find(term::kClamp) == economy::kNoNode);
    }
}

TEST_CASE("game score: ranking deduplicates skips invalid IDs and breaks ties by ID") {
    ScoreFixture f;
    const auto third = f.world.create_dynasty(StringId(3));
    (void)f.world.add_influence(third, 30000, InfluenceReason::Scenario);
    const std::array ids{f.rival, DynastyId{}, third, f.house, f.rival, DynastyId(999)};
    const auto hash = f.world.compute_hash();
    const auto ranked = dynasty_ranking(f.world, GameRules{}, ids, 1703);
    REQUIRE(ranked.size() == 3);
    CHECK(ranked[0] == ScoreRow{1703, third, 310});
    CHECK(ranked[1] == ScoreRow{1703, f.house, 20});
    CHECK(ranked[2] == ScoreRow{1703, f.rival, 20});
    CHECK(dynasty_ranking(f.world, GameRules{}, {}, 1703).empty());
    CHECK(f.world.compute_hash() == hash);
}
