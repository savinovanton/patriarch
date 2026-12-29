#include "pat/sim/army/losses.hpp"
#include "pat/sim/army/siege_math.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {

struct Investment {
    ArmyRules rules = ArmyRules::defaults();
    Siege siege;
    Fortress fortress;
    std::array<Army, 1> attackers{};

    Investment() {
        siege.started = Date::from_ymd(1703, 5, 1);
        siege.last_week = Date::from_ymd(1703, 5, 8);
        fortress.level = 2;
        fortress.holder = FortHolder::Rebels;
        fortress.garrison = 400;
        fortress.garrison_max = 400;
        fortress.stores_days = 90;
        attackers[0].comp[0] = 2400;
    }

    SiegeWeek week(bool winter = false, economy::Breakdown* out = nullptr) const {
        return siege_week(rules, siege, fortress, attackers, winter, out);
    }
};

}  // namespace

TEST_CASE("army siege MIL-A4: opening week and hunger capitulation on week thirteen") {
    Investment scenario;
    economy::Breakdown tree;
    const auto opening = scenario.week(false, &tree);
    CHECK(opening.siege.progress_pm == 65);
    CHECK(opening.fortress.stores_days == 83);
    CHECK(opening.fortress.garrison == 397);
    REQUIRE(opening.attacker_losses.size() == 1);
    CHECK(opening.attacker_losses[0] == Composition{14, 0, 0, 0});
    CHECK(opening.siege.losses_besieger == 14);
    CHECK(opening.siege.losses_garrison == 3);
    CHECK(opening.siege.started == scenario.siege.started);
    CHECK(opening.siege.last_week == scenario.siege.last_week);
    CHECK(opening.fortress.holder == FortHolder::Rebels);
    CHECK(opening.fortress.wall_pm == 1000);
    CHECK(opening.siege.stage == SiegeStage::Investing);
    CHECK_FALSE(opening.capitulated);
    CHECK(scenario.attackers[0].comp[0] == 2400);
    CHECK(scenario.fortress.garrison == 400);
    CHECK(tree.root().code == siege_term::kProgress);
    CHECK(tree.root().unit == economy::Unit::Permille);
    CHECK(tree.total() == 65);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
    CHECK(scenario.week().siege == opening.siege);
    CHECK(scenario.week().fortress == opening.fortress);
    for (int week = 1; week <= 13; ++week) {
        const auto result = scenario.week();
        CHECK(result.capitulated == (week == 13));
        for (std::size_t k = 0; k < kBranchCount; ++k)
            scenario.attackers[0].comp[k] -= result.attacker_losses[0][k];
        scenario.siege = result.siege;
        scenario.fortress = result.fortress;
    }
    CHECK(scenario.fortress.stores_days == 0);
    CHECK(scenario.siege.progress_pm < 1000);
    CHECK(scenario.siege.stage == SiegeStage::Starving);
}

TEST_CASE("army siege winter: scale rates before truncating casualties") {
    Investment scenario;
    const auto normal = scenario.week();
    const auto winter = scenario.week(true);
    CHECK(winter.siege.progress_pm == normal.siege.progress_pm);
    CHECK(winter.attacker_losses[0] == Composition{21, 0, 0, 0});
    CHECK(winter.fortress.garrison == 396);
    scenario.attackers[0].comp[0] = 150;
    CHECK(scenario.week().attacker_losses[0][0] == 0);
    CHECK(scenario.week(true).attacker_losses[0][0] == 1);
}

TEST_CASE("army siege MIL-A4: full-strength artillery table capitulates in eight weeks") {
    Investment scenario;
    scenario.attackers[0].comp[2] = 100;
    // The worked table holds both compositions fixed, ignoring besieger losses as well as
    // the garrison losses mentioned in the example's note.
    scenario.rules.siege_besieger_loss_pm = 0;
    scenario.rules.siege_garrison_loss_pm = 0;
    scenario.rules.siege_hunger_loss_pm = 0;
    constexpr std::array<std::uint16_t, 8> progress{101, 211, 332, 466, 617, 789, 989, 1000};
    for (std::size_t week = 0; week < progress.size(); ++week) {
        economy::Breakdown tree;
        const auto result = scenario.week(false, &tree);
        CHECK(result.siege.progress_pm == progress[week]);
        CHECK(result.fortress.wall_pm == 900 - 100 * week);
        CHECK(result.siege.stage == (week >= 3 ? SiegeStage::Breached : SiegeStage::Investing));
        CHECK(result.capitulated == (week == 7));
        CHECK(result.fortress.garrison == 400);
        CHECK(result.attacker_losses[0] == Composition{});
        CHECK(tree.is_consistent());
        const auto artillery = tree.find(siege_term::kArtillery);
        REQUIRE(artillery != economy::kNoNode);
        CHECK(tree.node(artillery).value == 40);
        scenario.siege = result.siege;
        scenario.fortress = result.fortress;
    }
    CHECK(scenario.fortress.stores_days == 34);
}

TEST_CASE("army siege MIL-A4: evolving artillery and garrison still capitulate in eight weeks") {
    Investment scenario;
    scenario.attackers[0].comp[2] = 100;
    for (int week = 1; week <= 8; ++week) {
        const auto result = scenario.week();
        CHECK(result.capitulated == (week == 8));
        for (std::size_t k = 0; k < kBranchCount; ++k)
            scenario.attackers[0].comp[k] -= result.attacker_losses[0][k];
        scenario.siege = result.siege;
        scenario.fortress = result.fortress;
    }
    CHECK(scenario.siege.progress_pm == 1000);
    CHECK(scenario.siege.losses_besieger > 0);
    CHECK(scenario.siege.losses_garrison > 0);
    CHECK(scenario.fortress.stores_days == 34);
}

TEST_CASE("army siege MIL-A4: full-strength infantry waits thirteen weeks for starvation") {
    Investment scenario;
    scenario.rules.siege_besieger_loss_pm = 0;
    scenario.rules.siege_garrison_loss_pm = 0;
    scenario.rules.siege_hunger_loss_pm = 0;
    for (int week = 1; week <= 13; ++week) {
        const auto result = scenario.week();
        CHECK(result.capitulated == (week == 13));
        CHECK(result.siege.progress_pm == 65 * week);
        CHECK(result.fortress.wall_pm == 1000);
        scenario.siege = result.siege;
        scenario.fortress = result.fortress;
    }
    CHECK(scenario.siege.progress_pm == 845);
    CHECK(scenario.fortress.stores_days == 0);
}

TEST_CASE("army siege hunger: remaining stores cross the strict starvation boundary") {
    Investment scenario;
    scenario.fortress.stores_days = 37;
    const auto stocked = scenario.week();
    CHECK(stocked.fortress.stores_days == 30);
    CHECK(stocked.fortress.garrison == 397);
    CHECK(stocked.siege.stage == SiegeStage::Investing);
    scenario.fortress.stores_days = 36;
    const auto hungry = scenario.week();
    CHECK(hungry.fortress.stores_days == 29);
    CHECK(hungry.fortress.garrison == 392);
    CHECK(hungry.siege.stage == SiegeStage::Starving);
    CHECK(scenario.week(true).fortress.garrison == 388);
    scenario.fortress.stores_days = 6;
    const auto empty = scenario.week();
    CHECK(empty.fortress.stores_days == 0);
    CHECK(empty.capitulated);
    CHECK(empty.fortress.holder == FortHolder::Rebels);
}

TEST_CASE("army siege progress: clamp applied gain and preserve retaking for the caller") {
    Investment scenario;
    scenario.siege.progress_pm = 990;
    scenario.siege.losses_besieger = 27;
    scenario.siege.losses_garrison = 12;
    economy::Breakdown tree;
    const auto result = scenario.week(false, &tree);
    CHECK(result.capitulated);
    CHECK(result.siege.progress_pm == 1000);
    CHECK(result.siege.losses_besieger == 41);
    CHECK(result.siege.losses_garrison == 15);
    CHECK(result.fortress.garrison == 397);
    CHECK(result.fortress.holder == FortHolder::Rebels);
    CHECK(tree.total() == 10);
    CHECK(tree.is_consistent());
    const auto limit = tree.find(siege_term::kProgressLimit);
    REQUIRE(limit != economy::kNoNode);
    CHECK(tree.node(limit).value == -55);
}

TEST_CASE("army siege artillery: opening defence and resulting walls determine progress and stage") {
    Investment scenario;
    const auto infantry_only = scenario.week();
    scenario.attackers[0].comp[2] = 100;
    const auto with_artillery = scenario.week();
    CHECK(infantry_only.siege.progress_pm == 65);
    CHECK(with_artillery.siege.progress_pm == 101);
    CHECK(with_artillery.fortress.wall_pm == 900);
    scenario.attackers[0].comp[0] = 0;
    CHECK(scenario.week().siege.progress_pm == 36);
    scenario.fortress.wall_pm = 700;
    CHECK(scenario.week().siege.stage == SiegeStage::Breached);
    CHECK(scenario.week().fortress.wall_pm == 600);
    scenario.fortress.stores_days = 30;
    CHECK(scenario.week().siege.stage == SiegeStage::Starving);
}

TEST_CASE("army siege artillery: rule values control damage and walls cannot underflow") {
    Investment scenario;
    scenario.attackers[0].comp = {0, 0, 100, 0};
    scenario.rules.branches[2].siege_value = 2000;
    scenario.rules.siege_wall_dmg = 500;
    const auto custom = scenario.week();
    CHECK(custom.siege.progress_pm == 18);
    CHECK(custom.fortress.wall_pm == 900);
    CHECK(scenario.week(true).fortress.wall_pm == custom.fortress.wall_pm);
    scenario.rules.siege_wall_dmg = 0;
    CHECK(scenario.week().fortress.wall_pm == 1000);
    scenario.rules.siege_wall_dmg = 500;
    scenario.fortress.wall_pm = 50;
    const auto destroyed = scenario.week();
    CHECK(destroyed.fortress.wall_pm == 0);
    CHECK(destroyed.siege.stage == SiegeStage::Breached);
    scenario.fortress.wall_pm = 0;
    CHECK(scenario.week().fortress.wall_pm == 0);
    scenario.attackers[0].comp[2] = 1;
    scenario.rules.branches[2].siege_value = 1000;
    scenario.fortress.wall_pm = 1000;
    CHECK(scenario.week().fortress.wall_pm == 1000);  // Fractional damage truncates down.
}

TEST_CASE("army siege multiple attackers: combined power and separate ordered loss allocation") {
    Investment scenario;
    std::array<Army, 2> attackers{};
    attackers[0].id = 9;
    attackers[0].comp = {1000, 1000, 0, 1000};
    attackers[1].id = 3;
    attackers[1].comp = {100, 0, 100, 0};
    const auto result = siege_week(scenario.rules, scenario.siege, scenario.fortress, attackers, false);
    CHECK(result.siege.progress_pm == 84);
    REQUIRE(result.attacker_losses.size() == 2);
    CHECK(result.attacker_losses[0] == Composition{5, 6, 0, 7});
    CHECK(result.attacker_losses[1] == Composition{1, 0, 0, 0});
    CHECK(result.siege.losses_besieger == 19);
    // Branch men are combined before their siege contribution is truncated.
    attackers[0].comp = {2, 0, 0, 0};
    attackers[1].comp = {2, 0, 0, 0};
    scenario.rules.siege_defence[2] = 1;
    scenario.fortress.garrison = 0;
    CHECK(siege_week(scenario.rules, scenario.siege, scenario.fortress, attackers, false).siege.progress_pm ==
          100);
}

TEST_CASE("army siege zero defence: positive power capitulates and no power avoids division") {
    Investment scenario;
    scenario.fortress.wall_pm = 0;
    scenario.fortress.garrison = 0;
    economy::Breakdown tree;
    const auto undefended = scenario.week(false, &tree);
    CHECK(undefended.capitulated);
    CHECK(undefended.siege.progress_pm == 1000);
    CHECK(tree.total() == 1000);
    CHECK(tree.is_consistent());
    scenario.attackers[0].comp = {};
    const auto empty = scenario.week(false, &tree);
    CHECK_FALSE(empty.capitulated);
    CHECK(empty.siege.progress_pm == 0);
    CHECK(tree.total() == 0);
    CHECK(tree.is_consistent());
    const auto no_attackers = siege_week(scenario.rules, scenario.siege, scenario.fortress, {}, false);
    CHECK(no_attackers.attacker_losses.empty());
    CHECK(no_attackers.siege.progress_pm == 0);
}

TEST_CASE("army siege bounds: full compositions and casualty rates saturate safely") {
    Investment scenario;
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    scenario.attackers[0].comp = {max, max, max, max};
    scenario.fortress.garrison = max;
    scenario.rules.siege_besieger_loss_pm = 1000;
    scenario.rules.siege_garrison_loss_pm = 1000;
    scenario.rules.siege_winter_pm = 3000;
    scenario.siege.losses_besieger = max - 1;
    scenario.siege.losses_garrison = max - 1;
    economy::Breakdown tree;
    const auto result = scenario.week(true, &tree);
    CHECK(result.attacker_losses[0] == scenario.attackers[0].comp);
    CHECK(result.fortress.garrison == 0);
    CHECK(result.siege.losses_besieger == max);
    CHECK(result.siege.losses_garrison == max);
    CHECK(result.siege.progress_pm <= 1000);
    CHECK(tree.is_consistent());
    CHECK_FALSE(tree.truncated());
    CHECK(distribute_total_losses(scenario.rules, Composition{10, 20, 30, 40}, max) ==
          Composition{10, 20, 30, 40});
}
