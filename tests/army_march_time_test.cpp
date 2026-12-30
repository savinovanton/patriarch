#include "pat/sim/army/march_time.hpp"

#include <doctest/doctest.h>

#include <array>
#include <limits>

using namespace pat::sim;
using namespace pat::sim::army;

namespace {
const economy::BreakdownNode& term(const economy::Breakdown& b, std::uint16_t code) {
    const auto index = b.find(code);
    REQUIRE(index != economy::kNoNode);
    return b.node(index);
}

void check_tree(const economy::Breakdown& b, const EdgeTime& result) {
    CHECK(b.total() == result.days);
    CHECK(b.root().code == march_term::kTotal);
    CHECK(b.root().unit == economy::Unit::Score);
    CHECK(b.size() == 7);
    CHECK_FALSE(b.truncated());
    CHECK(b.is_consistent());
    for (std::size_t i = 0; i < b.size(); ++i) {
        const auto node = static_cast<economy::NodeIndex>(i);
        CHECK(b.depth(node) < economy::kBreakdownMaxDepth);
        CHECK_FALSE(economy::term_key(b.node(node).code).empty());
        if (i > 0) {
            CHECK(b.node(node).parent == economy::kRootNode);
            CHECK(b.node(node).unit == b.root().unit);
        }
    }
}
}  // namespace

TEST_CASE("army march time: complete MIL-A1 table and applied breakdown") {
    struct Example {
        Composition comp;
        int month;
        Terrain terrain;
        Road road;
        std::int64_t velocity;
        int days;
    };
    const std::array examples{
        Example{{2000, 0, 0, 0}, 7, Terrain::Plain, Road::None, 20000, 6},
        Example{{2000, 0, 0, 0}, 4, Terrain::Plain, Road::None, 11000, 11},
        Example{{2000, 0, 0, 0}, 4, Terrain::Plain, Road::Tract, 13750, 9},
        Example{{2000, 0, 0, 0}, 4, Terrain::Forest, Road::None, 7700, 16},
        Example{{2000, 0, 0, 0}, 1, Terrain::Plain, Road::None, 22000, 6},
        Example{{2000, 0, 300, 0}, 7, Terrain::Plain, Road::None, 12000, 10},
        Example{{0, 2000, 0, 0}, 7, Terrain::Plain, Road::None, 30000, 4},
    };
    const auto rules = ArmyRules::defaults();
    for (const auto& ex : examples) {
        CAPTURE(ex.month);
        CAPTURE(ex.days);
        const GraphEdge edge{0, 1, 120, ex.road};
        const auto departure = Date::from_ymd(1700, ex.month, 1);
        economy::Breakdown b;
        const auto time = march_time(rules, ex.comp, edge, ex.terrain, departure, &b);
        CHECK(time.days == ex.days);
        CHECK(time.v_road == ex.velocity);
        CHECK(time == march_time(rules, ex.comp, edge, ex.terrain, departure));
        check_tree(b, time);
        CHECK(term(b, march_term::kLength).value == 120);
        CHECK(term(b, march_term::kSpeed).factor_permille == time.v_base);
        CHECK(term(b, march_term::kSeason).factor_permille == rules.seasons[ex.month - 1].move_pm);
        CHECK(term(b, march_term::kRoad).factor_permille == (ex.road == Road::Tract ? 1250 : 1000));
        CHECK(term(b, march_term::kRounding).value == time.days - 120000 / time.v_road);
    }
}

TEST_CASE("army march time: exact five percent threshold and limiting branch") {
    auto rules = ArmyRules::defaults();
    const GraphEdge edge{0, 1, 120, Road::None};
    const auto july = Date::from_ymd(1700, 7, 1);
    CHECK(march_time(rules, Composition{951, 0, 49, 0}, edge, Terrain::Plain, july).days == 6);
    CHECK(march_time(rules, Composition{950, 0, 50, 0}, edge, Terrain::Plain, july).days == 10);
    CHECK(limiting_branch(rules, Composition{951, 0, 49, 0}) == Branch::Infantry);
    CHECK(limiting_branch(rules, Composition{950, 0, 50, 0}) == Branch::Artillery);
    CHECK(march_time(rules, Composition{9501, 0, 499, 0}, edge, Terrain::Plain, july).days == 6);
    CHECK(limiting_branch(rules, Composition{9501, 0, 499, 0}) == Branch::Infantry);
    CHECK(limiting_branch(rules, Composition{19, 0, 1, 0}) == Branch::Artillery);
    CHECK(limiting_branch(rules, Composition{20, 0, 1, 0}) == Branch::Infantry);
    CHECK(limiting_branch(rules, Composition{}) == Branch::Infantry);
    for (std::size_t k = 0; k < kBranchCount; ++k) {
        Composition single{};
        single[k] = 1;
        CHECK(limiting_branch(rules, single) == static_cast<Branch>(k));
        CHECK(march_time(rules, single, edge, Terrain::Plain, july).v_base ==
              std::int64_t{rules.branches[k].speed_kmd} * 1000);
    }
    const auto max = std::numeric_limits<std::uint32_t>::max();
    CHECK(limiting_branch(rules, Composition{max, max, max, max}) == Branch::Artillery);
    rules.movement_slow_share_pm = 1000;
    CHECK(limiting_branch(rules, Composition{1, 1, 1, 1}) == Branch::Artillery);
    rules.branches[0].speed_kmd = rules.branches[2].speed_kmd;
    CHECK(limiting_branch(rules, Composition{1, 0, 1, 0}) == Branch::Infantry);
}

TEST_CASE("army march time: departure month boundaries and every terrain") {
    const auto rules = ArmyRules::defaults();
    const Composition comp{2000, 0, 0, 0};
    const GraphEdge edge{0, 1, 120, Road::Tract};
    for (int month = 1; month <= 12; ++month) {
        for (std::size_t k = 0; k < kTerrainCount; ++k) {
            economy::Breakdown b;
            const auto time = march_time(
                rules, comp, edge, static_cast<Terrain>(k + 1), Date::from_ymd(1700, month, 1), &b);
            CHECK(time ==
                  edge_days(120, 20, rules.terrains[k].move_pm, rules.seasons[month - 1].move_pm, 1250));
            check_tree(b, time);
        }
    }
    CHECK(march_time(rules, comp, edge, Terrain::Plain, Date::from_ymd(1700, 3, 31)).v_season == 16000);
    CHECK(march_time(rules, comp, edge, Terrain::Plain, Date::from_ymd(1700, 4, 1)).v_season == 11000);
    CHECK(march_time(rules, comp, edge, Terrain::Plain, Date::from_ymd(1700, 12, 31)).v_season == 21000);
    CHECK(march_time(rules, comp, edge, Terrain::Plain, Date::from_ymd(1701, 1, 1)).v_season == 22000);
}

TEST_CASE("army march time: step truncation rounding minimum and purity") {
    auto rules = ArmyRules::defaults();
    rules.branches[0].speed_kmd = 13;
    rules.terrains[0].move_pm = 777;
    rules.seasons[6].move_pm = 553;
    rules.movement_road_pm = 1251;
    const Composition comp{1000, 0, 0, 0};
    const GraphEdge edge{0, 1, 120, Road::Tract};
    const auto departure = Date::from_ymd(1700, 7, 31);
    const auto original = rules;
    economy::Breakdown b;
    const auto time = march_time(rules, comp, edge, Terrain::Plain, departure, &b);
    CHECK(time.v_base == 13000);
    CHECK(time.v_terrain == 10101);
    CHECK(time.v_season == 5585);
    CHECK(time.v_road == 6986);
    CHECK(time.days == 18);
    CHECK(term(b, march_term::kSpeed).value == -111);
    CHECK(term(b, march_term::kTerrain).value == 2);
    CHECK(term(b, march_term::kSeason).value == 10);
    CHECK(term(b, march_term::kRoad).value == -4);
    CHECK(term(b, march_term::kRounding).value == 1);
    check_tree(b, time);
    economy::Breakdown repeated;
    CHECK(time == march_time(rules, comp, edge, Terrain::Plain, departure, &repeated));
    CHECK(b == repeated);
    CHECK(rules == original);
    CHECK(comp == Composition{1000, 0, 0, 0});
    CHECK(edge == GraphEdge{0, 1, 120, Road::Tract});
    CHECK(departure == Date::from_ymd(1700, 7, 31));
    for (const int length : {0, 1, 13, 26, 27}) {
        const auto defaults = ArmyRules::defaults();
        const GraphEdge short_edge{0, 1, length, Road::None};
        const auto result =
            march_time(defaults, comp, short_edge, Terrain::Plain, Date::from_ymd(1700, 7, 1), &b);
        CHECK(result.days == (length == 0 ? 1 : (length + 19) / 20));
        check_tree(b, result);
    }
}
