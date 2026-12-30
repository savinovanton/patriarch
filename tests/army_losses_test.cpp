#include "pat/sim/army/losses.hpp"

#include <doctest/doctest.h>

#include <limits>

using namespace pat::sim::army;

TEST_CASE("army losses: zero, complete and excessive casualties") {
    const auto rules = ArmyRules::defaults();
    const Composition comp{2000, 1000, 500, 300};
    CHECK(distribute_losses(rules, {}, 100) == Composition{});
    CHECK(distribute_losses(rules, comp, 0) == Composition{});
    CHECK(distribute_losses(rules, comp, 3800) == comp);
    CHECK(distribute_losses(rules, comp, std::numeric_limits<std::uint32_t>::max()) == comp);
}

TEST_CASE("army losses: size and vulnerability determine largest remainders") {
    auto rules = ArmyRules::defaults();
    CHECK(distribute_losses(rules, Composition{1000, 1000, 1000, 1000}, 100) == Composition{23, 26, 23, 28});
    CHECK(distribute_losses(rules, Composition{1000, 1000, 1000, 1000}, 43) == Composition{10, 11, 10, 12});
    rules.branches[0].vuln = 1000;
    rules.branches[1].vuln = 9000;
    CHECK(distribute_losses(rules, Composition{2, 8, 0, 0}, 5) == Composition{0, 5, 0, 0});
}

TEST_CASE("army losses: remainder ties favor the smaller present branch index") {
    auto rules = ArmyRules::defaults();
    for (auto& branch : rules.branches)
        branch.vuln = 1000;
    CHECK(distribute_losses(rules, Composition{10, 10, 10, 10}, 3) == Composition{1, 1, 1, 0});
    CHECK(distribute_losses(rules, Composition{0, 10, 10, 10}, 2) == Composition{0, 1, 1, 0});
}

TEST_CASE("army losses: capped branches redistribute through successive bounded passes") {
    auto rules = ArmyRules::defaults();
    rules.branches[0].vuln = 10000;
    rules.branches[1].vuln = 100;
    rules.branches[2].vuln = rules.branches[3].vuln = 1;
    CHECK(distribute_losses(rules, Composition{1, 2, 100, 100}, 103) == Composition{1, 2, 50, 50});
    rules.branches[1].vuln = 1;
    CHECK(distribute_losses(rules, Composition{1, 10, 10, 10}, 3) == Composition{1, 1, 1, 0});
}

TEST_CASE("army losses: validated maxima and full u32 compositions retain exact totals") {
    auto rules = ArmyRules::defaults();
    for (auto& branch : rules.branches)
        branch.vuln = 10000;
    CHECK(distribute_losses(rules, Composition{10000, 10000, 10000, 10000}, 39999) ==
          Composition{10000, 10000, 10000, 9999});

    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    CHECK(distribute_losses(rules, Composition{max, max, max, max}, max) ==
          Composition{1073741824, 1073741824, 1073741824, 1073741823});
    rules.branches[0].vuln = 1;
    rules.branches[1].vuln = 10000;
    CHECK(distribute_losses(rules, Composition{max, max, 0, 0}, max) ==
          Composition{429454, 4294537841, 0, 0});
}
